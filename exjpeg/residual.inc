// exjpeg - residual coder with prediction (metainfo version 2)
//
// The BMP is predicted from the decoded JPEG by online least squares (ols.inc). Inputs: differences to the
// decoded samples around the position in all channels, the errors of the already coded samples next to it, and
// the decoded values before rounding. Two fits per channel: one for all positions, one for each position in the
// 2x2 chroma sampling pattern. What is coded is still the difference to the decoded sample, as in version 1:
// both predictions enter the logistic mixing of each binary decision as probabilities from a logistic
// distribution around them. Only a large predicted difference (an edited area) is subtracted first.
//
// Decoder and encoder have to get the same numbers in every build, so everything here is integer arithmetic.

// decoded JPEG, or a part of it
struct View {
  const byte *p;
  size_t st;
  const byte *row(int y) const { return p + size_t(y) * st; }
};

// The IDCT without rounding errors, in 1/64, not level shifted
static void exact_idct(const s16 *c, const u16 *q, int w, int h, int *o) {
  const s16 *bx = w == 16 ? dct_i16[0] : dct_i8[0], *by = h == 16 ? dct_i16[0] : dct_i8[0];
  int f[64], t[16 * 8];
  for(int i = 0; i < 64; i++)
    f[i] = iclamp(c[i] * q[i], -16383, 16383);
  for(int y = 0; y < h; y++)
    for(int u = 0; u < 8; u++) {
      int s = 64;
      for(int v = 0; v < 8; v++)
        s += f[v * 8 + u] * by[v * h + y];
      t[y * 8 + u] = s >> 7;
    }
  for(int y = 0; y < h; y++)
    for(int x = 0; x < w; x++) {
      int64_t s = 1 << 14;
      for(int u = 0; u < 8; u++)
        s += int64_t(t[y * 8 + u]) * bx[u * w + x];
      o[y * w + x] = int(s >> 15);
    }
}

// What the decoder's rounding removed: an exact decoder's result minus the decoded samples (pred), in 1/64,
// for the window W x H at ox,oy
static void lost_fraction(const Params &P, const Coefs *K, const View &pred, int ox, int oy, int W, int H, s16 *r) {
  typedef int64_t s64;
  Plane *U = g_work.U, &C = g_work.C, &T = g_work.T;
  for(int c = 0; c < P.nc; c++) {
    const int w = P.ibw(c), h = P.ibh(c), bw = P.bw(c), bh = P.bh(c);
    const int lo = P.color == COL_THOR ? -99999 : -32, hi = P.color == COL_THOR ? 99999 : 255 * 64 + 32;
    C.init(bw * w, bh * h);
    DQ D;
    D.init(P.idct, P.q[c]);
    int o[256];
    for(int by = 0; by < bh; by++)
      for(int bx = 0; bx < bw; bx++) {
        if(is_fast(P.idct) && w * h == 64) { // not accurate at all: its own unrounded result, which has 5 more bits
          float f[64];
          idct_block(D, K[c].at(bx, by), f);
          for(int i = 0; i < 64; i++)
            o[i] = int(min(max(f[i], -9999.0f), 9999.0f) * 64) - 128 * 64;
        } else
          exact_idct(K[c].at(bx, by), P.q[c], w, h, o);
        for(int y = 0; y < h; y++)
          for(int x = 0; x < w; x++)
            C.row(by * h + y)[bx * w + x] = iclamp(o[y * w + x] + 128 * 64, lo, hi);
      }
    Plane &V = U[c];
    V.init(P.W, P.H);
    if(c && ups_interpolates(P.ups, P.hs, P.vs) && P.ups != UPS_DCT && !(P.ups == UPS_IJG && P.hs == 2 && P.cw(c) <= 2)) {
      const int ch = P.ch(c);
      static Analyzer::Tap tx[MAX_SIZE], ty[MAX_SIZE];
      Analyzer::Ker kx, ky;
      kx.t = tx;
      ky.t = ty;
      if(P.ups == UPS_SWF || P.ups == UPS_SWH) {
        SwsUp S;
        S.init(P, g_taps[0], g_taps[1]);
        Analyzer::make_ker(S, P.W, P.H, kx, ky);
      } else {
        Analyzer::make_ker(P.ups, true, P.hs, P.W, P.cw(c), kx, P.hs == 2 && P.vs == 1);
        Analyzer::make_ker(P.ups, false, P.vs, P.H, ch, ky);
      }
      auto sum = [](const Analyzer::Tap &t, auto &&f) { // (the weights are multiples of 1/16384: exact in single precision)
        s64 s = 1 << 13;
        for(int j = 0; j < t.n; j++)
          s += s64(t.w[j] * 16384) * f(t.i[j]);
        return int(s >> 14);
      };
      T.init(P.W, ch);
      for(int y = 0; y < ch; y++)
        for(int x = 0; x < P.W; x++)
          T.row(y)[x] = sum(tx[x], [&](int i) { return C.row(y)[i]; });
      for(int y = 0; y < P.H; y++)
        for(int x = 0; x < P.W; x++)
          V.row(y)[x] = sum(ty[y], [&](int i) { return T.row(i)[x]; });
    } else {
      const int rh = c ? P.rh() : 1, rv = c ? P.rv() : 1;
      for(int y = 0; y < P.H; y++)
        for(int x = 0; x < P.W; x++)
          V.row(y)[x] = C.row(y / rv)[x / rh];
    }
  }
  const bool ycc = P.nc > 1 && P.color != COL_RGB;
  for(int y = 0; y < H; y++)
    for(int x = 0; x < W; x++, r += P.nc) {
      const byte *d = pred.row(y) + x * P.nc;
      int v[3];
      for(int c = 0; c < P.nc; c++)
        v[c] = U[c].row(y + oy)[x + ox];
      if(ycc) {
        const int a = v[0];
        const s64 cb = v[1] - 128 * 64, cr = v[2] - 128 * 64;
        v[0] = a + int((cr * 91881 + 32768) >> 16);
        v[1] = a - int((cb * 22554 + cr * 46802 + 32768) >> 16);
        v[2] = a + int((cb * 116130 + 32768) >> 16);
      }
      for(int c = 0; c < P.nc; c++)
        r[c] = s16(iclamp(v[c] - d[c] * 64, -4096, 4096));
    }
}

class ResidualCoder {
  typedef int64_t s64;
  typedef Coder::Cnt Cnt;
  enum { NB = 12, PHASES = 4 }; // decoded samples around the position, phases of the chroma sampling
  Coder &C;
  const LogTab &L = log_tab;
  const bool enc;
  s64 coded = 0;
  int rate = 0;

  // three sets of weights, each selected by its own context, results averaged
  template <int INPUTS, int S0, int S1, int S2> struct Mixer {
    enum { N = INPUTS + 1 };
    int w0[S0][N], w1[S1][N], w2[S2][N];
    Mixer() {
      const int v = 65536 * 5 / 4 / INPUTS;
      for(int i = 0; i < N; i++) {
        for(auto &w : w0)
          w[i] = v;
        for(auto &w : w1)
          w[i] = v;
        for(auto &w : w2)
          w[i] = v;
      }
    }
  };
  // one binary decision: counters cx, other inputs ex (logits)
  template <int NC, int NE, class M> int code(int b, Cnt *const (&cx)[NC], const int (&ex)[NE], M &m, int s0, int s1, int s2) {
    enum { N = NC + NE + 1 };
    static_assert(int(N) == int(M::N), "number of inputs");
    if((coded++ & 1023) == 0) // learning rate, 1/16
      rate = 16 + int(30 * 4096 / (4096 + coded));
    int s[N], q[3], sum = 0;
    for(int i = 0; i < NC; i++)
      s[i] = L.st[cx[i]->p >> 4];
    for(int i = 0; i < NE; i++)
      s[NC + i] = ex[i];
    s[N - 1] = 256;
    int *const w[3] = {m.w0[s0], m.w1[s1], m.w2[s2]};
    for(int k = 0; k < 3; k++) {
      s64 d = 0;
      for(int i = 0; i < N; i++)
        d += s64(w[k][i]) * s[i];
      q[k] = int(min<s64>(max<s64>(d >> 16, -2047), 2047));
      sum += q[k];
    }
    b = C.raw(b, u32(L.sq[((sum * 21845) >> 16) + 2048]));
    for(int k = 0; k < 3; k++) {
      const int err = (b ? 65535 : 0) - L.sq[q[k] + 2048];
      for(int i = 0; i < N; i++)
        w[k][i] += int((s64(s[i]) * err + (1 << 14)) >> 15) * rate / 16;
    }
    for(int i = 0; i < NC; i++)
      Coder::upd(*cx[i], b);
    return b;
  }
  int logit(int p) const { return L.st[iclamp(p, 0, 65535) >> 4]; }

  // a predicted difference and its usual error, 1/16; P(difference <= t)
  struct Guess {
    int mean, scale;
  };
  int cdf(const Guess &g, int t) const { return L.sq[iclamp((t * 16 + 8 - g.mean) * 256 / g.scale, -2047, 2047) + 2048]; }

  static int lim(int v, int a) { return iclamp(v, -a, a); }
  static int level(int s) { return s < 3 ? s : s < 5 ? 3 : s < 8 ? 4 : s < 12 ? 5 : s < 20 ? 6 : s < 32 ? 7 : s < 56 ? 8 : s < 96 ? 9 : s < 200 ? 10 : 11; }
  static int count_level(int k) { return k < 4 ? k : k < 6 ? 4 : k < 9 ? 5 : k < 14 ? 6 : k < 22 ? 7 : k < 34 ? 8 : k < 50 ? 9 : 10; }

  struct Fit : jols {
    Fit() { A = nullptr; }
    ~Fit() { Quit(); }
    Fit(const Fit &) = delete;
    void start(int inputs, int dec) { // (its memory: see mem_alloc)
      Init(inputs, dec);
      w[0] = w[1] = 0;
    }
  };

  Cnt blk[8 * 3];
  Coder::Num eg;
  Cnt z1[3 * 81], z2[3 * 32], z3[3 * 125 * 4], z4[3 * 64 * 12], z5[3 * 40 * 12], z6[3 * 40 * 64], z7[3 * 16 * 64 * 2];
  Cnt s1[3 * 81], s2[3 * 64 * 3], s3[3 * 40 * 3], s4[3 * 40 * 40];
  Cnt m1[3 * 12 * 40], m2[3 * 9 * 40], m3[3 * 12 * 40], m4[3 * 12 * 3 * 4], m5[3 * 16 * 12 * 40];
  Mixer<11, 27, 3 * 40, 3 * 64 * 3> mz;
  Mixer<6, 9, 3 * 40, 1> ms;
  Mixer<7, 9, 3 * 12, 1> mm;

public:
  explicit ResidualCoder(Coder &c) : C(c), enc(c.encoding()) {}

  // px: samples of the BMP, pred: decoded JPEG, frac: lost_fraction()
  void run(byte *px, const View &pred, const s16 *frac, int W, int H, int nc, int ox, int oy) {
    enum { M = 2, ROW = (MAX_SIZE + 2 * M) * 3 }; // border
    const int S = W * nc;
    // last three rows of the differences, last two of the prediction errors
    static s16 rows[5][ROW];
    for(auto &r : rows)
      memset(r, 0, (S + 2 * M * nc) * sizeof(s16));
    auto row = [&](int k) { return rows[k] + M * nc; };
    // the five rows of the decoded image around the current one, with a border
    static byte ring[5][ROW];
    auto img = [&](int y) { return ring[iclamp(y, 0, H - 1) % 5] + M * nc; };
    auto load = [&](int y) {
      for(int x = -M; x < W + M; x++)
        memcpy(img(y) + x * nc, pred.row(y) + iclamp(x, 0, W - 1) * nc, nc);
    };
    for(int y = 0; y < min(H, int(M)); y++)
      load(y);
    static const signed char nbx[NB] = {-1, 1, 0, 0, -1, 1, -1, 1, -2, 2, 0, 0}, nby[NB] = {0, 0, -1, 1, -1, -1, 1, 1, 0, 0, -2, 2};
    const byte *nb[NB];

    const int bw = cdiv(ox % 8 + W, 8), dx = ox & 7, dy = oy & 7;
    byte flag[2][MAX_BLOCKS + 2] = {}, *fu = flag[0], *fc = flag[1]; // blocks with any difference
    static int wrong[MAX_BLOCKS * 3], top[MAX_BLOCKS * 3];           // differences in the block: count, largest

    Fit fit[3][1 + PHASES];
    int scale[2][3][12], trend[2][3][PHASES] = {}; // usual error for each level of the neighbours' errors; recent error
    for(auto &a : scale)
      for(auto &b : a)
        for(int i = 0; i < 12; i++)
          b[i] = (4 + i * 6) << 8;
    const int own = nc > 1 ? 12 : 6, ni = own + nc * (NB + 2) + 1;
    for(int c = 0; c < nc; c++)
      for(int k = 0; k <= PHASES; k++)
        fit[c][k].start(ni, k ? 7 : 6);
    i32 in[JF_MAX + 4] = {};

    for(int y = 0; y < H; y++) {
      if(y == 0 || ((y + dy) & 7) == 0) {
        swap(fu, fc);
        memset(wrong, 0, bw * 3 * sizeof(int));
        memset(top, 0, bw * 3 * sizeof(int));
        const int y1 = min(H, ((y + dy) | 7) + 1 - dy);
        for(int b = 0; b < bw; b++) {
          int f = 0;
          if(enc)
            for(int j = y; j < y1 && !f; j++) {
              const int a = max(0, b * 8 - dx), z = min(W, b * 8 + 8 - dx);
              f = memcmp(px + (size_t(j) * W + a) * nc, pred.row(j) + a * nc, size_t(z - a) * nc) != 0;
            }
          fc[b + 1] = byte(C.bit(f, blk[fc[b] + 2 * fu[b + 1] + 4 * fu[b + 2]]));
        }
      }
      s16 *r = row(y % 3), *u = row((y + 2) % 3), *uu = row((y + 1) % 3), *g = row(3 + (y & 1)), *gu = row(4 - (y & 1));
      byte *d = px + size_t(y) * S;
      if(y + M < H)
        load(y + M);
      for(int j = 0; j < NB; j++)
        nb[j] = img(y + nby[j]) + nbx[j] * nc;
      for(int x = 0; x < W; x++) {
        const int b = (x + dx) >> 3, i0 = x * nc;
        const byte *p = img(y) + i0;
        if(!fc[b + 1]) {
          for(int c = 0; c < nc; c++)
            d[i0 + c] = p[c], r[i0 + c] = g[i0 + c] = 0;
          continue;
        }
        const s16 *fr = frac + size_t(y) * S + i0;
        const int phase = ((x + ox) & 1) + 2 * ((y + oy) & 1), pos = ((y + dy) & 7) * 8 + ((x + dx) & 7);
        // inputs which all channels share
        i32 *t = in + own;
        for(int c = 0; c < nc; c++) {
          for(int j = 0; j < NB; j++)
            *t++ = (nb[j][i0 + c] - p[c]) * 16;
          *t++ = (p[c] - 128) * 16;
          *t++ = fr[c] / 4;
        }
        *t = 256;
        for(int c = 0; c < nc; c++) {
          const int i = i0 + c, q = p[c];
          const int w = r[i - nc], n = u[i], ne = u[i + nc], nw = u[i - nc], ww = r[i - 2 * nc], nn = uu[i];
          const int p1 = c ? r[i - 1] : 0, p2 = c > 1 ? r[i - 2] : 0; // the other channels of this pixel
          in[0] = w * 16, in[1] = n * 16, in[2] = ne * 16, in[3] = nw * 16, in[4] = ww * 16, in[5] = nn * 16;
          for(int k = 0, j = 6; k < nc; k++)
            if(k != c) {
              in[j++] = k < c ? r[i0 + k] * 16 : 0;
              in[j++] = r[i0 - nc + k] * 16;
              in[j++] = u[i0 + k] * 16;
            }
          Fit *const F[2] = {&fit[c][0], &fit[c][1 + phase]};
          int e[2];
          for(int k = 0; k < 2; k++) {
            const i64 v = (F[k]->predict(in) + (1 << 15)) >> 16;
            e[k] = int(min<i64>(max<i64>(v, -q * 16), (255 - q) * 16));
          }
          // the fit with the smaller recent errors leads
          const int lead = trend[1][c][phase] < trend[0][c][phase];
          const int ge = ((2 * g[i - nc] + 2 * gu[i] + gu[i + nc] + gu[i - nc] + 2) * 8 / 6) / 8, lv = level(ge);
          Guess A = {e[lead], max(1, scale[0][c][lv] >> 8)}, B = {e[!lead], max(1, scale[1][c][lv] >> 8)};
          const int base = abs(A.mean) > 250 && abs(A.mean) > 8 * A.scale ? (A.mean + 8) >> 4 : 0;
          A.mean -= base * 16;
          B.mean -= base * 16;

          const int am = base ? lim(A.mean, 8) + 20 : lim(A.mean, 19) + 20, fq = iclamp((fr[c] + 128) / 8, 0, 31), other = p1 || p2;
          const int sum = 2 * abs(w) + 2 * abs(n) + abs(ne) + abs(nw) + abs(ww) + abs(nn), sl = level(sum), zone = other ? 2 : sum != 0;
          const int cm = c * 40 + am, bi = b * 3 + c;
          int v = enc ? int(d[i]) - q - base : 0;

          Cnt *cz[7] = {&z1[(min(abs(w), 2) * 27 + min(abs(n), 2) * 9 + min(abs(p1), 2) * 3 + min(abs(p2), 2)) * 3 + c], &z2[c * 32 + sl * 2 + other], &z3[((c * 5 + lim(p1, 2) + 2) * 25 + (lim(p2, 2) + 2) * 5 + (w != 0) * 2 + (n != 0)) * 4 + (q == 0 || q == 255)], &z4[(c * 64 + fq * 2 + other) * 12 + sl], &z5[cm * 12 + lv], &z6[cm * 64 + fq], &z7[((c * 16 + count_level(wrong[bi])) * 64 + pos) * 2 + other]};
          const int ez[4] = {-logit(max(cdf(A, 0) - cdf(A, -1), 8)), iclamp((16 - min(A.scale, 40)) * 16, -1024, 1024), -logit(max(cdf(B, 0) - cdf(B, -1), 8)), iclamp((B.mean - A.mean) * 16, -1024, 1024)};
          if(code(v != 0, cz, ez, mz, (c * 3 + zone) * 3 + (lv < 2 ? 0 : lv < 5 ? 1 : 2), cm, (c * 64 + pos) * 3 + (wrong[bi] > 4 ? 2 : wrong[bi] > 0))) {
            auto below = [&](const Guess &a) {
              const int l = cdf(a, -1), h = 65536 - cdf(a, 0);
              return logit(int(s64(l) * 65535 / (l + h + 1)));
            };
            Cnt *cs[4] = {&s1[c * 81 + (lim(p1, 1) + 1) * 27 + (lim(p2, 1) + 1) * 9 + (lim(w, 1) + 1) * 3 + lim(n, 1) + 1], &s2[(c * 64 + fq) * 3 + lim(p1, 1) + 1], &s3[cm * 3 + lim(p1, 1) + 1], &s4[cm * 40 + fq]};
            const int es[2] = {below(A), below(B)};
            const int s = code(v < 0, cs, es, ms, c * 3 + zone, cm, 0);
            // size - 1 in unary
            auto more = [&](const Guess &a, int k) { // P(size > k + 1 | size > k)
              const int t1 = s ? cdf(a, -k - 2) : 65536 - cdf(a, k + 1), t2 = s ? cdf(a, -k - 1) : 65536 - cdf(a, k);
              return logit(int(s64(t1) * 65535 / (t2 + 1)));
            };
            const int m = abs(v) - 1, a = min(max(abs(p1), abs(p2)), 8), side = A.mean == 0 ? 0 : (A.mean < 0) == (s != 0) ? 1 : 2;
            int k = 0;
            for(; k < 24; k++) {
              Cnt *cn[5] = {&m1[(c * 12 + sl) * 40 + k], &m2[(c * 9 + a) * 40 + k], &m3[(c * 12 + lv) * 40 + k], &m4[((c * 12 + lv) * 3 + side) * 4 + min(k, 3)], &m5[((c * 16 + min(top[bi], 15)) * 12 + lv) * 40 + k]};
              const int en[2] = {more(A, k), more(B, k)};
              if(!code(k < m, cn, en, mm, c * 3 + min(k, 2), c * 12 + lv, 0))
                break;
            }
            if(k == 24)
              k += int(min<u32>(C.num(u32(m - 24), eg), 1 << 16));
            v = s ? -k - 1 : k + 1;
          } else
            v = 0;
          const int o = q + base + v, diff = base + v;
          if(o < 0 || o > 255)
            fail("damaged metainfo");
          d[i] = byte(o);
          r[i] = s16(diff);
          wrong[bi] += diff != 0;
          top[bi] = max(top[bi], abs(v));
          g[i] = s16(abs(v * 16 - A.mean));
          scale[0][c][lv] += ((abs(v * 16 - A.mean) << 8) * 3 / 4 - scale[0][c][lv]) >> 6;
          scale[1][c][lv] += ((abs(v * 16 - B.mean) << 8) * 3 / 4 - scale[1][c][lv]) >> 6;
          for(int k = 0; k < 2; k++) {
            trend[k][c][phase] += ((min(abs(diff * 16 - e[k]), 400) << 12) - trend[k][c][phase]) >> 7;
            F[k]->update(diff * 16);
          }
        }
      }
    }
  }
};
