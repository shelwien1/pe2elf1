// exjpeg - find the JPEG behind decoded pixels: colour transform, block grid, chroma
// subsampling and upsampling filter, quantization tables, IDCT flavour, coefficients.

// sample observations: value must lie in [lo,hi], t = best guess, wt = 1 for exact samples
struct ObsPlane {
  int w = 0, h = 0;
  float *lo = nullptr, *hi = nullptr, *t = nullptr, *wt = nullptr;
  Buf<float> m; // memory of all four
  void resize(int W, int H) {
    w = W;
    h = H;
    size_t n = size_t(W) * H;
    m.resize(n * 4);
    lo = m.p;
    hi = lo + n;
    t = hi + n;
    wt = t + n;
  }
  void init(int W, int H) {
    resize(W, H);
    for(size_t i = 0, n = size_t(W) * H; i < n; i++)
      lo[i] = -INF, hi[i] = INF, t[i] = 128, wt[i] = 0;
  }
  void copy(const ObsPlane &A) {
    resize(A.w, A.h);
    memcpy(m.p, A.m.p, m.n * sizeof(float));
  }
  // are all samples of a block known exactly?
  bool known(int x0, int y0, int bw, int bh) const {
    for(int y = 0; y < bh; y++) {
      const float *p = wt + size_t(y0 + y) * w + x0;
      for(int x = 0; x < bw; x++)
        if(p[x] < 0.9f)
          return false;
    }
    return true;
  }
  // number of known samples, 0 if all of them are equal: such a block fits every table and every decoder
  int content(int x0, int y0, int bw, int bh, int *unclipped = nullptr) const {
    const size_t p = size_t(y0) * w + x0;
    int known = 0, full = 0;
    bool flat = true;
    for(int y = 0; y < bh; y++)
      for(size_t i = p + size_t(y) * w, e = i + bw; i < e; i++) {
        known += wt[i] >= 0.9f;
        full += wt[i] >= 1;
        flat &= t[i] == t[p];
      }
    if(unclipped)
      *unclipped = full;
    return flat ? 0 : known;
  }
  // known, but only as a bound: nothing for statistics
  bool clipped(size_t i) const { return wt[i] < 1 && (t[i] <= 0 || t[i] >= 255); }
  void block(int x0, int y0, int bw, int bh, Obs &o) const {
    for(int y = 0; y < bh; y++) {
      size_t p = size_t(y0 + y) * w + x0;
      for(int x = 0; x < bw; x++) {
        int i = y * bw + x;
        o.lo[i] = lo[p + x];
        o.hi[i] = hi[p + x];
        o.t[i] = t[p + x];
        o.wt[i] = wt[p + x];
      }
    }
  }
  void exact(size_t i, float v, bool clip) {
    t[i] = v;
    wt[i] = 1;
    lo[i] = v - 0.5f;
    hi[i] = v + 0.5f;
    if(clip) {
      if(v <= 0)
        lo[i] = -INF, wt[i] = 0.95f;
      if(v >= 255)
        hi[i] = INF, wt[i] = 0.95f;
    }
  }
  void soft(size_t i, float v, float w) {
    t[i] = v;
    wt[i] = w;
    lo[i] = -INF;
    hi[i] = INF;
  }
};

// integer colour transforms with separable offsets: R=Y+dr[Cr], G=Y+dg(Cb,Cr), B=Y+db[Cb]
struct YccInv {
  int dr[256], db[256];
  s16 ir[1024], ib[1024];
  const ColorTab &T;
  bool stb;
  s16 up[2][1024], dn[2][1024]; // for db and dr: first value with an offset >= i-512, last one with <= i-512
  explicit YccInv(int color) : T(color_tab(color)), stb(color == COL_STB) {
    for(int i = 0; i < 1024; i++)
      ir[i] = ib[i] = -1;
    for(int i = 0; i < 256; i++) {
      int o[3];
      ycc2rgb(color, T, 0, i, i, o);
      dr[i] = o[0];
      db[i] = o[2];
      ir[dr[i] + 512] = s16(i);
      ib[db[i] + 512] = s16(i);
    }
    for(int c = 0; c < 2; c++) {
      const int *d = c ? dr : db;
      for(int i = 0, a = 0, b = -1; i < 1024; i++) {
        while(a < 256 && d[a] < i - 512)
          a++;
        while(b < 255 && d[b + 1] <= i - 512)
          b++;
        up[c][i] = s16(a);
        dn[c][i] = s16(b);
      }
    }
  }
  int dg(int cb, int cr) const { return stb ? ((1 << 19) + T.gr[cr] + T.gb[cb]) >> 20 : (T.gr[cr] + T.gb[cb]) >> 16; }
  // exact integer preimage of an unclipped pixel (unique if it exists)
  bool inv(int r, int g, int b, int *o) const {
    int y0 = int(0.299f * r + 0.587f * g + 0.114f * b + 0.5f);
    for(int k = 0; k < 5; k++) {
      static const int d[5] = {0, -1, 1, -2, 2};
      int y = y0 + d[k];
      if(y < 0 || y > 255)
        continue;
      int cr = ir[r - y + 512], cb = ib[b - y + 512];
      if(cr < 0 || cb < 0 || y + dg(cb, cr) != g)
        continue;
      o[0] = y;
      o[1] = cb;
      o[2] = cr;
      return true;
    }
    return false;
  }
  // ranges of Y, Cb, Cr for a pixel with clipped channels
  bool range(const byte *s, int *lo, int *hi) const {
    for(int i = 0; i < 3; i++)
      lo[i] = 255, hi[i] = 0;
    for(int y = 0; y < 256; y++) {
      int a[3], b[3] = {0, 0, 0};
      a[0] = a[1] = a[2] = 0;
      for(int c = 0; c < 2; c++) {
        const int v = s[c ? 0 : 2], d = v - y + 512;
        a[c] = v > 0 ? up[c][d] : 0;
        b[c] = v < 255 ? dn[c][d] : 255;
      }
      if(a[0] > b[0] || a[1] > b[1])
        continue;
      // (G falls with both of them)
      if((s[1] > 0 && y + dg(a[0], a[1]) < s[1]) || (s[1] < 255 && y + dg(b[0], b[1]) > s[1]))
        continue;
      lo[0] = min(lo[0], y);
      hi[0] = y;
      for(int c = 0; c < 2; c++)
        lo[c + 1] = min(lo[c + 1], a[c]), hi[c + 1] = max(hi[c + 1], b[c]);
    }
    return lo[0] <= hi[0];
  }
};
static const YccInv ycc_invs[6] = {YccInv(COL_YCC6), YccInv(COL_YCC9), YccInv(COL_STB), YccInv(COL_FFS), YccInv(COL_FFF), YccInv(COL_FFC)};
inline const YccInv &ycc_inv(int color) { return ycc_invs[color_index(color)]; }

// set of blocks of one component
struct BlockSet {
  byte m[MAX_BLOCKS * MAX_BLOCKS / 8];
  void clear(size_t n) { memset(m, 0, (n + 7) / 8); }
  void add(size_t i) { m[i >> 3] |= byte(1 << (i & 7)); }
  bool has(size_t i) const { return m[i >> 3] >> (i & 7) & 1; }
};
static BlockSet g_wrong[4]; // blocks with wrong pixels; for solve_chroma
static Coefs g_best[4];     // best coefficients so far, same use

static const byte std_luma[64] = {16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62, 18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
static const byte std_chroma[64] = {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99};
inline void std_table(const byte *b, int quality, bool baseline, u16 *q) {
  int s = quality < 50 ? 5000 / quality : 200 - quality * 2;
  for(int i = 0; i < 64; i++)
    q[i] = u16(iclamp((b[i] * s + 50) / 100, 1, baseline ? 255 : 32767));
}

// quality of a standard table, 0 = it's none; comp = preferred one of the two tables
inline int std_quality(const u16 *q, int comp) {
  for(int i = 0; i < 400; i++) {
    u16 t[64];
    std_table(((i / 100 & 1) != 0) != (comp > 0) ? std_chroma : std_luma, 100 - i % 100, i < 200, t);
    if(!memcmp(t, q, sizeof t))
      return 100 - i % 100;
  }
  return 0;
}

// quality of the most similar standard table: the steps have the smallest average ratio to it
inline int near_quality(const u16 *q, int comp) {
  int best = 100;
  double bd = 1e30;
  for(int ql = 100; ql > 0; ql--) {
    u16 t[64];
    std_table(comp > 0 ? std_chroma : std_luma, ql, true, t);
    double d = 0;
    for(int k = 0; k < 64; k++)
      d += fabs(log(double(q[k]) / t[k]));
    if(d < bd)
      bd = d, best = ql;
  }
  return best;
}

// "90 luma / ~98 chroma"; ql, qc: quality, 0 = custom table (~ the nearest standard one), -1 = any, nothing depends on it
struct QualityText {
  char s[64];
  QualityText(const Params &P, int ql, int qc) {
    char t[2][16];
    for(int c = 0; c < 2; c++) {
      const int q = c ? qc : ql;
      q < 0 ? snprintf(t[c], sizeof t[c], "any") : snprintf(t[c], sizeof t[c], "%s%d", q ? "" : "~", q ? q : near_quality(P.q[c], c));
      if(P.nc == 1 || P.color == COL_RGB) {
        memcpy(s, t[0], sizeof t[0]);
        return;
      }
    }
    snprintf(s, sizeof s, "%s luma / %s chroma", t[0], t[1]);
  }
};

struct AnalyzerState {
  int W0 = 0, H0 = 0, nc = 0;
  const byte *px = nullptr; // BMP samples
  Params P = {};
  int ox = 0, oy = 0; // JPEG parameters and position of the BMP inside of the JPEG image
  int quality[3] = {-1, -1, -1};
  double evidence = 0;
  size_t bad = 0; // BMP samples the final prediction gets wrong
  float pv[3][64] = {};
  double conf[3][64] = {}; // prior variances; evidence for each quantizer step
  int effort = 1;
  const YccInv *yi = nullptr, *yt = nullptr; // inverse colour tables: normal lines, last lines of swscale
  bool fast = false;                         // steps follow the integer AAN scaling
  float dcb = 0;                             // DC shift of decoders which truncate instead of rounding
  enum { MAX_UNS = 3000 };
  int unsolved[3] = {}, uns[3][MAX_UNS]; // unsolved blocks: number, the first ones
  int want_idct = -1, hint_idct = -1;
  List<int, IDCT_N> idcts; // flavours which fit about as well
  bool want_ones[2] = {false, false}, hint_ones[2] = {false, false};
  int hint_quality[2] = {0, 0};
  List<int, COL_N> similar; // colour models which fit almost as well as the best one
};

static double g_start = now();

struct Analyzer : AnalyzerState {
  Coefs K[3];
  ObsPlane F[3]; // full-resolution observations
  ObsPlane O[3]; // component-resolution observations
  Buf<byte> pred;

  const YccInv *inv_of(int y) const { return yt && P.tail(y) ? yt : yi; }
  bool half_known() const { return P.color == COL_FFX || P.color == COL_FFH; } // integer luma, fractional chroma

  // forget everything except for the memory
  void start(int w, int h, int n, const byte *p) {
    (AnalyzerState &)*this = AnalyzerState();
    W0 = w;
    H0 = h;
    nc = n;
    px = p;
    for(Coefs &k : K)
      k.clear();
  }

  void log(const char *f, ...) const __attribute__((format(PRINTF, 2, 3))) {
    if(!g_verbose)
      return;
    fprintf(stderr, "[%6.2f] ", now() - g_start);
    va_list a;
    va_start(a, f);
    vfprintf(stderr, f, a);
    va_end(a);
  }

  // ---- colour --------------------------------------------------------------------------------

  double member_rate(int color, size_t &cnt) const {
    const YccInv &I = ycc_inv(color);
    size_t a = 0, b = 0;
    parfor(H0, [&](int y) {
      size_t ok = 0, all = 0;
      const byte *s = px + size_t(y) * W0 * 3;
      for(int x = 0; x < W0; x++, s += 3) {
        int o[3];
        if(s[0] - 1u < 254u && s[1] - 1u < 254u && s[2] - 1u < 254u)
          all++, ok += I.inv(s[0], s[1], s[2], o);
      }
      add_to(a, ok);
      add_to(b, all);
    });
    cnt = a;
    return b ? double(a) / b : 0;
  }

  // full-resolution observations in JPEG coordinates
  void make_full() {
    int w = (cdiv(ox + W0, 32) + 1) * 32, h = (cdiv(oy + H0, 32) + 1) * 32;
    for(int c = 0; c < P.nc; c++)
      F[c].init(w, h);
    yi = P.nc == 3 && P.color > COL_RGB && !chroma_frac(P.color) ? &ycc_inv(P.color) : nullptr;
    yt = P.nc == 3 && (P.color == COL_FFS || P.color == COL_FFH) ? &ycc_inv(COL_FFC) : nullptr;
    parfor(H0, [&](int y) {
      const byte *s = px + size_t(y) * W0 * nc;
      size_t i = size_t(y + oy) * w + ox;
      const YccInv *yi = inv_of(y + oy);
      const bool hk = half_known() && !yi;
      for(int x = 0; x < W0; x++, s += nc, i++) {
        if(P.color <= COL_RGB) {
          for(int c = 0; c < P.nc; c++)
            F[c].exact(i, s[c], true);
          continue;
        }
        int r = s[0], g = s[1], b = s[2];
        bool in = r - 1u < 254u && g - 1u < 254u && b - 1u < 254u;
        float v[3];
        v[0] = 0.299f * r + 0.587f * g + 0.114f * b;
        v[1] = 128 + (b - v[0]) * (1 / 1.772f);
        v[2] = 128 + (r - v[0]) * (1 / 1.402f);
        if(yi) {
          int o[3], lo[3], hi[3];
          if(in ? yi->inv(r, g, b, o) : yi->range(s, lo, hi)) {
            for(int c = 0; c < 3; c++)
              if(in || lo[c] == hi[c])
                F[c].exact(i, float(in ? o[c] : lo[c]), true);
              else {
                F[c].soft(i, min(max(v[c], float(lo[c])), float(hi[c])), 0.5f);
                if(lo[c] > 0)
                  F[c].lo[i] = lo[c] - 0.5f;
                if(hi[c] < 255)
                  F[c].hi[i] = hi[c] + 0.5f;
              }
          } else
            for(int c = 0; c < 3; c++)
              F[c].soft(i, v[c], in ? 0.05f : 0.02f);
        } else if(hk && in) {
          int a, b2;
          if(luma_range(s, a, b2)) {
            const float f = 1.0f / float(1 << chroma_frac(P.color));
            int l, h;
            F[0].t[i] = a == b2 ? float(a) : min(max(v[0] + 0.79f, float(a)), float(b2));
            F[0].wt[i] = 1;
            F[0].lo[i] = a - 0.5f;
            F[0].hi[i] = b2 + 0.5f;
            for(int c = 1; c < 3; c++) {
              int l2, h2, k = c == 1 ? 2 : 0;
              linear(c, s[k] - b2, l, h2);
              linear(c, s[k] - a, l2, h);
              const float y0 = (s[k] + (P.color == COL_FFH ? 0.5f : 0.f) - F[0].t[i]) / (c == 1 ? 1.772f : 1.402f) + 128;
              F[c].lo[i] = (l - 0.5f) * f + 128;
              F[c].hi[i] = (h + 0.5f) * f + 128;
              F[c].t[i] = a == b2 ? (F[c].lo[i] + F[c].hi[i]) / 2 : y0;
              F[c].wt[i] = 1;
            }
          } else
            for(int c = 0; c < 3; c++)
              F[c].soft(i, v[c], 0.05f);
        } else
          for(int c = 0; c < 3; c++)
            in ? F[c].exact(i, v[c], false) : F[c].soft(i, v[c], 0.05f);
      }
    });
  }

  // half_known(): range of (fractional, zero-centered) chroma c for a given difference of its main channel to the luma
  void linear(int c, int d, int &l, int &h) const {
    const int sh = P.color == COL_FFX ? 22 : 16, r = P.color == COL_FFX ? 1 << 21 : 0, k = c == 1 ? 14516 : 11485;
    l = -(1 << 20);
    h = 1 << 20;
    bound(d, d, k, r, sh, l, h);
  }
  // intersect l..h with the solutions of lo <= (k*a+r)>>sh <= hi
  static void bound(int lo, int hi, int k, long long r, int sh, int &l, int &h) {
    auto fl = [](long long a, long long b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
    long long A = lo * (1ll << sh) - r, B = (hi + 1) * (1ll << sh) - 1 - r, a = k > 0 ? -fl(-A, k) : -fl(B, -k), b = k > 0 ? fl(B, k) : fl(-A, -k);
    l = int(max<long long>(l, a));
    h = int(min<long long>(h, b));
  }
  // possible luma values of an unclipped pixel
  bool luma_range(const byte *s, int &a, int &b) const {
    const int y0 = int(0.299f * s[0] + 0.587f * s[1] + 0.114f * s[2] + 0.5f), c0 = 128 << chroma_frac(P.color);
    static const ColorTab T{};
    a = 1;
    b = 0;
    for(int y = max(0, y0 - 2); y <= min(255, y0 + 3); y++) {
      int vl, vh, ul, uh, o[3];
      linear(2, s[0] - y, vl, vh);
      linear(1, s[2] - y, ul, uh);
      if(vl > vh || ul > uh)
        continue;
      ycc2rgb(P.color, T, 0, ul + c0, vl + c0, o);
      if(y + o[1] < s[1])
        continue;
      ycc2rgb(P.color, T, 0, uh + c0, vh + c0, o);
      if(y + o[1] > s[1])
        continue;
      if(a > b)
        a = y;
      b = y;
    }
    return a <= b;
  }

  // ---- lattice statistics ----------------------------------------------------------------------

  // coefficients of (a sample of) the exactly known blocks: absolute values, sorted
  struct Stat {
    float *v = nullptr; // memory for 64 * cap values
    int cap = 0;        // even
    int n[64] = {}, blocks = 0;
    int seen[64] = {}, every[64]; // number of values, every how many of them was kept: the rare ones all stay
    void use(float *mem, int c) {
      v = mem;
      cap = c;
      clear();
    }
    void clear() {
      for(int k = 0; k < 64; k++)
        n[k] = seen[k] = 0, every[k] = 1;
      blocks = 0;
    }
    float *d(int k) const { return v + size_t(k) * cap; }
    void add(int k, float x) {
      if(seen[k]++ % every[k])
        return;
      float *p = d(k);
      if(n[k] == cap) { // full: drop half of them
        n[k] /= 2;
        every[k] *= 2;
        for(int i = 0; i < n[k]; i++)
          p[i] = p[2 * i];
      }
      p[n[k]++] = x;
    }
    void done(bool threads) {
      auto f = [this](int k) { sort(d(k), n[k], [](float a, float b) { return a < b; }); };
      if(threads)
        return parfor(64, f);
      for(int k = 0; k < 64; k++)
        f(k);
    }
  };
  // one or more of them which share a table
  struct Stats {
    const Stat *s[3];
    int n;
    Stats(const Stat *a, const Stat *b = nullptr, const Stat *c = nullptr) : s{a, b, c}, n(c ? 3 : b ? 2 : 1) {}
    const Stat *const *begin() const { return s; }
    const Stat *const *end() const { return s + n; }
  };
  enum { MAXQ = 2047, MAX_STAT = 96000, MAX_GATHER = 200000 };
  static float *stat_mem(int i) { // for find_quant and requant
    static float m[4][64 * MAX_STAT];
    return m[i];
  }

  // log-likelihood of samples under a lattice of step q relative to a continuous distribution
  struct Dens { // residual -> density of (wrapped) noise
    enum { R = 32, N = R * 40 };
    float sigma, g[N];
    explicit Dens(float s) : sigma(s) {
      for(int i = 0; i < N; i++) {
        double x = double(i) / R;
        auto n = [&](double sd) { return exp(-x * x / (2 * sd * sd)) / (sd * 2.5066283); };
        g[i] = float(0.96 * n(s) + 0.04 * n(3 * s));
      }
    }
    float at(float r) const {
      int i = int(fabsf(r) * R + 0.5f);
      return u32(i) < u32(N) ? g[i] : 0;
    }
    double ll(const Stat &S, int k, float q, float thr) const {
      const float *d = S.d(k);
      const int n = S.n[k];
      double s = 0;
      float iq = 1.0f / q;
      bool small = q < 6 * sigma * 3;
      // d is sorted; noise of zero coefficients must not count against large steps
      thr = max(thr, min(0.35f * q, 7 * sigma));
      const int b = first(d, n, thr), step = max(1, (n - b) / 1500);
      for(int i = b + step / 2; i < n; i += step) {
        float v = d[i];
        float m = rintf(v * iq);
        float p = m > 0 ? at(v - m * q) : 0;
        if(small)
          for(int k = 1; k < 5 && k * q < 8 * sigma; k++) {
            p += at(v - (m + k) * q);
            if(m - k > 0)
              p += at(v - (m - k) * q);
          }
        s += ::log(0.98 * q * p + 0.02);
      }
      return s * double(step) * S.every[k];
    }
    // number of sorted values below thr
    static int first(const float *d, int n, float thr) {
      int a = 0;
      while(n > 0) {
        const int h = n / 2;
        d[a + h] < thr ? (a += h + 1, n -= h + 1) : n = h;
      }
      return a;
    }
  };

  // about maxblk blocks of the grid at dx,dy
  void gather(const ObsPlane &A, const Geom &G, Stat &S, int maxblk = MAX_GATHER, float dcb = 0, int dx = 0, int dy = 0) const {
    const int bw = (A.w - dx) / G.w, bh = (A.h - dy) / G.h;
    // 0: not known or clipped, 1: normal, 2: all rows or all columns are alike, so the rounding errors aren't independent
    auto kind = [&](int bx, int by) {
      const int x0 = bx * G.w + dx, y0 = by * G.h + dy;
      if(!A.known(x0, y0, G.w, G.h))
        return 0;
      const size_t p = size_t(y0) * A.w + x0;
      const float *t = &A.t[p];
      bool r = true, c = true;
      for(int y = 0; y < G.h; y++)
        for(int x = 0; x < G.w; x++)
          if(A.clipped(p + size_t(y) * A.w + x))
            return 0;
      for(int y = 0; y < G.h; y++)
        for(int x = 0; x < G.w; x++)
          r &= t[size_t(y) * A.w + x] == t[x], c &= t[size_t(y) * A.w + x] == t[size_t(y) * A.w];
      return r || c ? 2 : 1;
    };
    int num[3] = {};
    for(int by = 0; by < bh; by++)
      for(int bx = 0; bx < bw; bx++)
        num[kind(bx, by)]++;
    const int kinds = num[1] < 8 && num[2] > num[1] ? 2 : 1, all = num[1] + (kinds > 1 ? num[2] : 0);
    const int step = max(1, all / maxblk);
    S.clear();
    int i = 0, next = step / 2;
    for(int k = 1; k <= kinds; k++)
      for(int by = 0; by < bh; by++)
        for(int bx = 0; bx < bw; bx++) {
          if(kind(bx, by) != k || i++ != next)
            continue;
          next += step;
          float s[256], D[64];
          for(int y = 0; y < G.h; y++)
            for(int x = 0; x < G.w; x++)
              s[y * G.w + x] = A.t[size_t(by * G.h + dy + y) * A.w + bx * G.w + dx + x] - 128;
          G.fdct(s, D);
          D[0] += dcb;
          for(int j = 0; j < 64; j++)
            if(fabsf(D[j]) >= 0.6f)
              S.add(j, fabsf(D[j]));
          S.blocks++;
        }
    S.done(all > 10000);
  }

  static int max_cand(const Stat &S, int k, float thr) {
    float mn = 1e9f, mx = 0;
    for(int i = 0; i < S.n[k]; i++) {
      const float v = S.d(k)[i];
      mx = max(mx, v);
      if(v >= thr)
        mn = min(mn, v);
    }
    return min<int>(mn > 200 && mn < 1e8f ? int(MAXQ) : 255, int(mx + 2));
  }

  // best quantizer step per coefficient; several planes may share the table
  // plausible step from the surrounding known ones (log-domain average); mode = value shared by most neighbours
  static void guess_q(const u16 *q, const char *un, float *g, int *mode) {
    for(int k = 0; k < 64; k++) {
      double s = 0, w = 0;
      int cnt[2048] = {}, n = 0;
      for(int j = 0; j < 64; j++) {
        if(un[j] || !q[j] || j == k)
          continue;
        int dy = (j >> 3) - (k >> 3), dx = (j & 7) - (k & 7);
        int d2 = dx * dx + dy * dy;
        double a = 1.0 / (d2 * d2);
        s += a * ::log(double(q[j]));
        w += a;
        if(d2 <= 8)
          n++, cnt[min<int>(q[j], 2047)]++;
      }
      g[k] = w > 0 ? float(s / w) : 2.5f;
      mode[k] = 0;
      for(int v = 1; v < 2048; v++)
        if(n >= 2 && cnt[v] * 10 >= n * 6)
          mode[k] = v;
    }
  }

  bool fast_of(int c) const { return fast && !(c && P.ups == UPS_DCT && P.hs * P.vs > 1); }

  void fit_q(Stats S, float sigma, float thr, u16 *q, double *ll, bool fs, const float *g = nullptr, const int *mode = nullptr) const {
    Dens N(sigma);
    parfor(64, [&](int k) {
      q[k] = 0;
      ll[k] = 0;
      int mq = 0;
      double best = g ? -1e30 : 0;
      for(auto s : S)
        mq = max(mq, max_cand(*s, k, thr));
      for(int c = 1; c <= mq; c++) {
        float e = eff_step(fs, c, k);
        if(e > 1e5f)
          continue;
        double l = 0;
        for(auto s : S)
          l += N.ll(*s, k, e, thr);
        double p = l;
        if(g) {
          double z = (::log(double(c)) - g[k]) / 0.25;
          p -= z * z / 2;
          if(c == mode[k])
            p += 3;
        }
        if(p > best + 1e-6)
          best = p, ll[k] = l, q[k] = u16(c);
      }
      if(ll[k] < (q[k] >= 6 ? 1.0 : 3.0))
        ll[k] = 0, q[k] = 0; // too few nonzero samples to tell
    });
  }

  // evidence (nats per sample of the plane) that the plane is a JPEG component on this grid
  double lattice(const ObsPlane &A, const Geom &G, float sigma, int dx = 0, int dy = 0, int maxblk = 800) const {
    enum { CAP = 1600 };
    float mem[64 * CAP];
    Stat S;
    S.use(mem, CAP);
    gather(A, G, S, maxblk, 0, dx, dy);
    if(!S.blocks)
      return 0;
    u16 q[64];
    double ll[64];
    fit_q(&S, sigma, sigma * 3.4f, q, ll, false);
    double s = 0;
    for(int k = 0; k < 64; k++)
      s += max(0.0, ll[k] - 3);
    return s / S.blocks;
  }
  float sigma_of(int c) const { return P.color == COL_THOR ? 0.2f : P.color == COL_FFH ? 0.36f : 0.31f + 0 * c; }

  // offset of the 8x8 grid by the number of vanishing high frequencies
  void find_grid(const ObsPlane &A, int &gx, int &gy) const {
    enum { lim = 8 };
    const Geom &G = get_geom(8, 8);
    double e0 = lattice(A, G, sigma_of(0));
    log("grid: evidence at (0,0) %.3f\n", e0);
    gx = gy = 0;
    if(e0 > 4)
      return;
    double sc[lim * lim];
    parfor(lim * lim, [&](int o) {
      int dx = o % lim, dy = o / lim;
      double z = 0, n = 0;
      int bw = (A.w - dx) / 8, bh = (A.h - dy) / 8;
      int step = max(1, bw * bh / 1500);
      for(int i = step / 2; i < bw * bh; i += step) {
        float s[64], D[64];
        int x0 = i % bw * 8 + dx, y0 = i / bw * 8 + dy;
        bool ok = true;
        for(int y = 0; y < 8; y++)
          for(int x = 0; x < 8; x++) {
            size_t p = size_t(y0 + y) * A.w + x0 + x;
            ok &= A.wt[p] >= 0.9f && !A.clipped(p);
            s[y * 8 + x] = A.t[p] - 128;
          }
        if(!ok)
          continue;
        G.fdct(s, D);
        float e = 0;
        for(int k = 1; k < 64; k++)
          e += fabsf(D[k]);
        if(e < 40)
          continue;
        for(int k = 1; k < 64; k++)
          z += fabsf(D[k]) < 0.9f;
        n += 63;
      }
      sc[o] = n > 0 ? z / n : 0;
    });
    int id[lim * lim];
    for(int i = 0; i < lim * lim; i++)
      id[i] = i;
    sort(id, lim * lim, [&](int a, int b) { return sc[a] != sc[b] ? sc[a] > sc[b] : a < b; });
    double be = e0;
    for(int j = 0; j < 4 && j < lim * lim; j++) {
      int o = id[j];
      if(!o)
        continue;
      double e = lattice(A, G, sigma_of(0), o % lim, o / lim);
      log("grid: (%d,%d) zeros %.3f vs %.3f, evidence %.3f\n", o % lim, o / lim, sc[o], sc[0], e);
      if(e > be * 1.3 + 0.3)
        be = e, gx = o % lim, gy = o / lim;
    }
  }

  // ---- chroma resampling ---------------------------------------------------------------------------

  // merge cells of rh x rv replicated samples; returns cells with contradicting / varying exact samples
  void merge(const ObsPlane &A, int rh, int rv, ObsPlane &C, size_t *viol = nullptr, size_t *act = nullptr) const {
    C.init(A.w / rh, A.h / rv);
    size_t nv = 0, na = 0;
    parfor(C.h, [&](int y) {
      size_t n = 0;
      for(int x = 0; x < C.w; x++) {
        float lo = -INF, hi = INF, ts = 0, ws = 0, e = 0;
        bool ex = false, con = false;
        for(int j = 0; j < rv; j++)
          for(int i = 0; i < rh; i++) {
            size_t p = size_t(y * rv + j) * A.w + x * rh + i;
            float w = A.wt[p];
            if(w <= 0)
              continue;
            if(w >= 0.9f) {
              if(ex && A.t[p] != e)
                con = true;
              ex = true;
              e = A.t[p];
            }
            lo = max(lo, A.lo[p]);
            hi = min(hi, A.hi[p]);
            ts += w * A.t[p];
            ws += w;
          }
        size_t o = size_t(y) * C.w + x;
        if(con)
          n++;
        if(ws <= 0)
          continue;
        if(lo > hi) {
          C.soft(o, ts / ws, 0.3f);
          continue;
        }
        C.lo[o] = lo;
        C.hi[o] = hi;
        if(ex && !con)
          C.exact(o, e, true);
        else if(hi - lo < 1.01f)
          C.t[o] = (lo + hi) / 2, C.wt[o] = 1;
        else
          C.t[o] = min(max(ts / ws, lo), hi), C.wt[o] = min(0.5f, ws);
      }
      add_to(nv, n);
    });
    for(int y = 0; y < C.h; y++)
      for(int x = 0; x < C.w; x++) {
        size_t o = size_t(y) * C.w + x;
        if(C.wt[o] < 0.9f)
          continue;
        na += (x + 1 < C.w && C.wt[o + 1] >= 0.9f && C.t[o + 1] != C.t[o]) || (y + 1 < C.h && C.wt[o + C.w] >= 0.9f && C.t[o + C.w] != C.t[o]);
      }
    if(viol)
      *viol = nv, *act = nv + na;
  }

  struct Tap {
    int n;
    int i[8];
    float w[8];
    void add(int k, float v) {
      for(int j = 0; j < n; j++)
        if(i[j] == k) {
          w[j] += v;
          return;
        }
      i[n] = k;
      w[n++] = v;
    }
  };
  struct Ker { // one direction of an upsampler; the memory comes from the user
    struct Out {
      int x;
      float w;
    };
    struct Outs {
      const Out *b, *e;
      const Out *begin() const { return b; }
      const Out *end() const { return e; }
    };
    int N = 0, n = 0;     // number of output and input samples
    Tap *t = nullptr;     // N: inputs of each output sample
    int *first = nullptr; // n+1: invert() lists the output samples each input sample is used for
    Out *out = nullptr;   // 8*N
    void init(int outputs, int inputs) {
      N = outputs;
      n = inputs;
      for(int x = 0; x < N; x++)
        t[x].n = 0;
    }
    void invert() {
      for(int i = 0; i <= n; i++)
        first[i] = 0;
      for(int x = 0; x < N; x++)
        for(int j = 0; j < t[x].n; j++)
          first[t[x].i[j]]++;
      for(int i = 0; i < n; i++)
        first[i + 1] += first[i];
      for(int x = N - 1; x >= 0; x--)
        for(int j = t[x].n - 1; j >= 0; j--)
          out[--first[t[x].i[j]]] = {x, t[x].w[j]};
    }
    Outs of(int i) const { return {out + first[i], out + first[i + 1]}; }
  };
  static void make_ker(int ups, bool horz, int s, int N, int n, Ker &k, bool h2v1 = false) {
    k.init(N, n);
    for(int x = 0; x < N; x++) {
      int a, b;
      float w;
      ups_kernel(ups, horz, s, x, n, a, b, w);
      if(h2v1 && ups == UPS_STB && x == 2 * n - 2 && n > 1)
        a = n - 2, b = n - 1;
      k.t[x].add(a, w);
      k.t[x].add(b, 1 - w);
    } // (a==b at the edges)
  }
  static void make_ker(const SwsUp &S, int W, int H, Ker &kx, Ker &ky) {
    kx.init(W, S.cw);
    ky.init(H, S.ch);
    for(int x = 0; x < W; x++) {
      const Taps &t = S.tx(x);
      for(int j = 0; j < t.n; j++)
        if(t.c[j])
          kx.t[x].add(S.sx(t.pos + j), float(t.c[j]) / 16384);
    }
    for(int y = 0; y < H; y++) {
      const Taps &t = S.ty(y);
      for(int j = 0; j < t.n; j++)
        if(t.c[j])
          ky.t[y].add(S.sy(t.pos + j), float(t.c[j]) / 4096);
    }
  }

  // invert an interpolating upsampler: weighted least squares, then (integer decoders) exact rounding repair.
  // init: decoded plane to start from, only the surroundings of contradicting pixels are changed then
  void deconv(const ObsPlane &A, const Params &Q, ObsPlane &C, const Plane *init = nullptr, size_t *viol = nullptr, size_t *act = nullptr, double *rms = nullptr) const {
    const int W = Q.W, H = Q.H, cw = Q.cw(1), ch = Q.ch(1);
    const bool sws = Q.ups == UPS_SWF || Q.ups == UPS_SWH;
    const size_t ns = size_t(cw) * ch, no = size_t(W) * H; // samples before and after upsampling
    Ker kx, ky;
    SwsUp S;
    const SwsUp *sw = sws ? &S : nullptr;
    Taps *th, *tv;
    float *c, *u, *den;
    char *todo, *kind;
    int *hraw, *acc;
    struct {
      int *d, w;
      int *row(int y) const { return d + size_t(y) * w; }
    } I;       // integer samples
    Block mem; // (this also runs in several threads at once)
    mem.add(kx.t, W);
    mem.add(ky.t, H);
    mem.add(kx.first, cw + 1);
    mem.add(ky.first, ch + 1);
    mem.add(kx.out, size_t(W) * 8);
    mem.add(ky.out, size_t(H) * 8);
    mem.add(c, ns);
    mem.add(den, ns);
    mem.add(u, no);
    mem.add(todo, ns);
    mem.add(I.d, ns);
    mem.add(th, sws ? Q.fw() : 0);
    mem.add(tv, sws ? Q.fh() : 0);
    mem.add(hraw, sws ? size_t(W) * ch : 0);
    mem.add(acc, sws ? no : 0);
    mem.add(kind, H);
    mem.get();
    I.w = cw;
    if(sws)
      S.init(Q, th, tv), make_ker(S, W, H, kx, ky);
    else
      make_ker(Q.ups, true, Q.hs, W, cw, kx, Q.hs == 2 && Q.vs == 1), make_ker(Q.ups, false, Q.vs, H, ch, ky);
    kx.invert();
    ky.invert();
    const float fs = 1.0f / float(1 << chroma_frac(Q.color));
    const bool hk = Q.color == COL_FFX || Q.color == COL_FFH;
    // average rounding error of truncated intermediate results
    auto bias = [&](int y) { return !sw || !sw->mode || (sw->mode == 3 && y + sw->py >= sw->end) ? 0.f : sw->mode == 9 ? -0.5f / 128 : sw->ty(y).n == 1 ? (Q.hs > 2 ? -0.5f / 8 : 0.f) : 0.5f - float(ky.t[y].n) * 0.5f / 8; };
    const bool integ = Q.color != COL_THOR;
    const float sc = integ ? 1.0f : 1.0f / 16;
    for(size_t k = 0; k < ns; k++)
      den[k] = 0, todo[k] = !init;
    auto infl = [&](int x, int y, auto &&f) {
      for(auto &v : ky.of(y))
        for(auto &h : kx.of(x))
          f(h.x, v.x, v.w * h.w);
    };
    // state of swscale's filters for the samples I: horizontal and vertical sums, updated incrementally
    auto part = [](int k, int c, int h) { return k == 1 ? (c * h) >> 16 : k == 2 ? h >> 4 : c * h; };
    auto sync = [&]() {
      if(!sw)
        return;
      for(int y = 0; y < ch; y++)
        for(int x = 0; x < W; x++) {
          const Tap &t = kx.t[x];
          int v = 0;
          for(int j = 0; j < t.n; j++)
            v += int(lrintf(t.w[j] * 16384)) * I.row(y)[t.i[j]];
          hraw[size_t(y) * W + x] = v;
        }
      for(int y = 0; y < H; y++) {
        const Tap &t = ky.t[y];
        const int k = kind[y] = char(sw->mode == 9 ? 0 : sw->mode == 0 || y + sw->py >= sw->end ? 3 : sw->ty(y).n == 1 ? 2 : 1);
        int *a = &acc[size_t(y) * W];
        static const int z[4] = {1 << 9, 4, 0, 1 << 18};
        for(int x = 0; x < W; x++)
          a[x] = z[k];
        for(int j = 0; j < t.n; j++) {
          const int c = int(lrintf(t.w[j] * 4096));
          const int *h = &hraw[size_t(t.i[j]) * W];
          for(int x = 0; x < W; x++)
            a[x] += part(k, c, min(h[x] >> 7, 32767));
        }
      }
    };
    auto off = [&](size_t p, int y, int a) {
      const int k = kind[y];
      float v = float(k == 0 ? a >> 10 : k == 3 ? iclamp(a >> 19, 0, 255) << sw->mode : a) * fs;
      return hk ? v < A.lo[p] - 1e-4f || v > A.hi[p] + 1e-4f : v != A.t[p];
    };
    auto miss = [&](int x, int y) {
      size_t p = size_t(y) * A.w + x;
      return A.wt[p] >= 0.9f && (sw ? off(p, y, acc[size_t(y) * W + x]) : float(ups_at(Q.ups, Q.hs, Q.vs, I, cw, ch, x, y)) != A.t[p]);
    };
    // is there a contradiction around sample x,y if it is changed by d?  all: number of them
    auto count = [&](int x, int y, int d, bool all) {
      int m = 0;
      int &v = I.row(y)[x];
      if(!sw) {
        v += d;
        for(auto &b : ky.of(y)) {
          for(auto &a : kx.of(x))
            m += miss(a.x, b.x);
          if(m && !all)
            break;
        }
        v -= d;
        return m;
      }
      const int *hr = &hraw[size_t(y) * W];
      for(auto &a : kx.of(x)) {
        const int X = a.x, h0 = min(hr[X] >> 7, 32767), h1 = min((hr[X] + d * int(lrintf(a.w * 16384))) >> 7, 32767);
        for(auto &b : ky.of(y)) {
          const int Y = b.x;
          size_t p = size_t(Y) * A.w + X;
          if(A.wt[p] < 0.9f)
            continue;
          const int k = kind[Y], c = int(lrintf(b.w * 4096));
          m += off(p, Y, acc[size_t(Y) * W + X] + part(k, c, h1) - part(k, c, h0));
        }
        if(m && !all)
          break;
      }
      return m;
    };
    auto change = [&](int x, int y, int d) {
      I.row(y)[x] += d;
      if(!sw)
        return;
      int *hr = &hraw[size_t(y) * W];
      for(auto &a : kx.of(x)) {
        const int X = a.x, h0 = min(hr[X] >> 7, 32767);
        hr[X] += d * int(lrintf(a.w * 16384));
        const int h1 = min(hr[X] >> 7, 32767);
        for(auto &b : ky.of(y)) {
          const int k = kind[b.x], c = int(lrintf(b.w * 4096));
          acc[size_t(b.x) * W + X] += part(k, c, h1) - part(k, c, h0);
        }
      }
    };
    for(int y = 0; y < ch; y++)
      for(int x = 0; x < cw; x++) {
        size_t k = size_t(y) * cw + x;
        if(init) {
          c[k] = init->row(y)[x] * sc;
          continue;
        }
        float s = 0, w = 0, s2 = 0, w2 = 0;
        for(int j = y * Q.vs; j < min(H, (y + 1) * Q.vs); j++)
          for(int i = x * Q.hs; i < min(W, (x + 1) * Q.hs); i++) {
            size_t p = size_t(j) * A.w + i;
            if(A.wt[p] >= 0.9f)
              s += A.t[p], w++;
            else if(A.wt[p] > 0)
              s2 += A.t[p], w2++;
          }
        c[k] = w > 0 ? s / w : w2 > 0 ? s2 / w2 : 128;
      }
    auto up = [&](int x, int y) {
      const Tap &a = kx.t[x], &b = ky.t[y];
      float v = 0;
      for(int j = 0; j < b.n; j++) {
        const float *r = &c[size_t(b.i[j]) * cw];
        float h = 0;
        for(int i = 0; i < a.n; i++)
          h += a.w[i] * r[a.i[i]];
        v += b.w[j] * h;
      }
      return v;
    };
    for(int y = 0; y < H; y++) {
      const float b = bias(y);
      for(int x = 0; x < W; x++)
        u[size_t(y) * W + x] = up(x, y) + b;
    }
    if(init) {
      if(integ) {
        for(size_t k = 0; k < ns; k++)
          I.d[k] = init->row(int(k / cw))[k % cw];
        sync();
      }
      for(int y = 0; y < H; y++)
        for(int x = 0; x < W; x++) {
          size_t p = size_t(y) * A.w + x;
          float q = u[size_t(y) * W + x];
          bool m = A.wt[p] < 0.9f ? q < A.lo[p] - 0.6f || q > A.hi[p] + 0.6f : integ ? miss(x, y) : q < A.lo[p] - 0.07f || q > A.hi[p] + 0.07f;
          if(!m)
            continue;
          const Tap &tx = kx.t[x], &ty = ky.t[y];
          for(int a = 0; a < ty.n; a++)
            for(int b = 0; b < tx.n; b++)
              if(fabsf(ty.w[a] * tx.w[b]) > 0.01f)
                todo[size_t(ty.i[a]) * cw + tx.i[b]] = 1;
        }
    }
    for(int it = 0; it < 8; it++)
      for(int y = 0; y < ch; y++)
        for(int x = 0; x < cw; x++) {
          size_t k = size_t(y) * cw + x;
          if(!todo[k])
            continue;
          float n = 0, d = 0;
          infl(x, y, [&](int X, int Y, float a) {
            size_t p = size_t(Y) * A.w + X;
            float w = A.wt[p];
            if(w <= 0)
              return;
            float q = u[size_t(Y) * W + X], r;
            if(w >= 0.9f)
              r = A.t[p] - q, w = 1;
            else if(A.lo[p] > -INF || A.hi[p] < INF) {
              r = q < A.lo[p] ? A.lo[p] - q : q > A.hi[p] ? A.hi[p] - q : 0;
              w = r != 0 ? 0.5f : 0.02f;
            } else
              r = A.t[p] - q, w *= 0.02f;
            n += w * a * r;
            d += w * a * a;
          });
          den[k] = d;
          if(d <= 0)
            continue;
          float e = n / d;
          if(fabsf(e) < 1e-3f)
            continue;
          c[k] += e;
          infl(x, y, [&](int X, int Y, float a) { u[size_t(Y) * W + X] += e * a; });
        }
    C.init(cdiv(A.w, Q.hs), cdiv(A.h, Q.vs));
    if(!integ) {
      double s = 0;
      size_t n = 0;
      if(rms) {
        for(int y = 0; y < H; y++)
          for(int x = 0; x < W; x++) {
            size_t p = size_t(y) * A.w + x;
            if(A.wt[p] < 0.9f)
              continue;
            bool nf = (x + 2 < W && fabsf(A.t[p + 2] - A.t[p]) > 1) || (y + 2 < H && fabsf(A.t[p + 2 * A.w] - A.t[p]) > 1);
            if(nf) {
              double e = A.t[p] - u[size_t(y) * W + x];
              s += e * e;
              n++;
            }
          }
        *rms = n ? sqrt(s / n) : 0;
        *act = n;
      }
      for(int y = 0; y < ch; y++)
        for(int x = 0; x < cw; x++) {
          size_t i = size_t(y) * cw + x, o = size_t(y) * C.w + x;
          if(den[i] > 0.35f || !todo[i]) {
            C.t[o] = c[i];
            C.wt[o] = 1;
            C.lo[o] = c[i] - 0.45f;
            C.hi[o] = c[i] + 0.45f;
          } else if(den[i] > 0)
            C.soft(o, c[i], 0.1f);
        }
      return;
    }
    for(size_t k = 0; k < ns; k++)
      if(todo[k])
        I.d[k] = iclamp(int(lrintf(c[k])), 0, 255);
    sync();
    // repair: +-1 on single samples around contradicting pixels as long as that helps
    for(int it = 0; it < 6; it++) {
      size_t fixed = 0;
      for(int y = 0; y < H; y++)
        for(int x = 0; x < W; x++) {
          if(!miss(x, y))
            continue;
          int bg = 0, bx = 0, by = 0, bd = 0;
          const Tap &tx = kx.t[x], &ty = ky.t[y];
          for(int j = 0; j < ty.n; j++)
            for(int i = 0; i < tx.n; i++) {
              if(fabsf(ty.w[j] * tx.w[i]) < 0.04f)
                continue;
              int a = tx.i[i], b = ty.i[j];
              const int v = I.row(b)[a], m0 = count(a, b, 0, true);
              for(int d = -1; d <= 1; d += 2) {
                if(v + d < 0 || v + d > 255)
                  continue;
                const int m1 = count(a, b, d, true);
                if(m0 - m1 > bg)
                  bg = m0 - m1, bx = a, by = b, bd = d;
              }
            }
          if(bg > 0)
            change(bx, by, bd), fixed++;
        }
      if(!fixed)
        break;
    }
    if(viol) {
      *viol = *act = 0;
      for(int y = 0; y < H; y++)
        for(int x = 0; x < W; x++) {
          size_t p = size_t(y) * A.w + x;
          if(A.wt[p] < 0.9f)
            continue;
          bool m = miss(x, y);
          *viol += m;
          *act += m || (x + 1 < W && A.wt[p + 1] >= 0.9f && A.t[p + 1] != A.t[p]) || (y + 1 < H && A.wt[p + A.w] >= 0.9f && A.t[p + A.w] != A.t[p]);
        }
    }
    for(int y = 0; y < ch; y++)
      for(int x = 0; x < cw; x++) {
        size_t i = size_t(y) * cw + x, o = size_t(y) * C.w + x;
        int m = 0, k = 0;
        float e = 0;
        infl(x, y, [&](int X, int Y, float a) {
          if(A.wt[size_t(Y) * A.w + X] >= 0.9f)
            k++, e += a * a, m += miss(X, Y);
        });
        if(k && !m) { // range of values without contradiction; wide at the image edge
          int v = I.d[i], r[2] = {v, v};
          for(int s = 0; s < 2; s++)
            for(int d = 1; d <= 8; d++) {
              int t = s ? v + d : v - d;
              if(t < 0 || t > 255) {
                r[s] = s ? 1000 : -1000;
                break;
              }
              if(count(x, y, t - v, false))
                break;
              r[s] = t;
            }
          if(r[0] == r[1]) {
            C.exact(o, float(v), true);
            continue;
          }
          C.soft(o, min(max(c[i], float(r[0])), float(r[1])), r[1] - r[0] < 2 ? 0.92f : 0.5f); /* >=0.9: good enough for statistics */
          if(r[0] > -1000 && r[0] > v - 8)
            C.lo[o] = r[0] - 0.5f;
          if(r[1] < 1000 && r[1] < v + 8)
            C.hi[o] = r[1] + 0.5f;
        } else if(den[i] > 0.01f || k)
          C.soft(o, c[i], 0.5f);
        else if(den[i] > 0)
          C.soft(o, c[i], 0.05f);
      }
  }

  // component-resolution observations of chroma plane c
  void comp_obs(int c, ObsPlane &C) const {
    if(ups_interpolates(P.ups, P.hs, P.vs) && P.ups != UPS_DCT)
      deconv(F[c], P, C);
    else if(P.rh() * P.rv() == 1)
      C.copy(F[c]);
    else
      merge(F[c], P.rh(), P.rv(), C);
  }
  const Geom &geom(int c) const { return get_geom(P.ibw(c), P.ibh(c)); }

  // liveliest window of the image in units of 64 pixels (JPEG coordinates); false = take all of it
  bool window(int &bx, int &by, int &w, int &h, int mx = 10, int my = 7) const {
    const int T = 64, tw = min(P.W / T, mx), th = min(P.H / T, my);
    bx = by = 0;
    w = P.W;
    h = P.H;
    if(size_t(P.W) * P.H <= size_t(T * T) * mx * my * 3 / 2 || !tw || !th)
      return false;
    const int nx = P.W / T, ny = P.H / T;
    static int a[(MAX_SIZE / T) * (MAX_SIZE / T)];
    memset(a, 0, size_t(nx) * ny * sizeof(int));
    parfor(ny, [&](int y) {
      for(int x = 0; x < nx; x++)
        for(int j = 0; j < T; j++)
          for(int i = 0; i + 1 < T; i++) {
            size_t p = size_t(y * T + j) * F[0].w + x * T + i;
            for(int c = 0; c < P.nc; c++)
              a[size_t(y) * nx + x] += (c ? 8 : 1) * (F[c].wt[p] >= 0.9f && F[c].wt[p + 1] >= 0.9f && fabsf(F[c].t[p] - F[c].t[p + 1]) > 0.9f);
          }
    });
    long best = -1;
    for(int y = 0; y + th <= ny; y++)
      for(int x = 0; x + tw <= nx; x++) {
        long s = 0;
        for(int j = 0; j < th; j++)
          for(int i = 0; i < tw; i++)
            s += a[size_t(y + j) * nx + x + i];
        if(s > best)
          best = s, bx = x * T, by = y * T;
      }
    w = tw * T;
    h = th * T;
    return true;
  }

  struct Layout {
    int hs, vs, ups, dx, dy;
    double v = 0, a = 0, ev = 0;
    int nb = 0;
    double rate() const { return a > 0 ? v / a : 0; }
    double score() const { return rate() > 0.3 ? -1 : ev * (1 - rate()); }
  };

  // plausible chroma layouts, best guess first; dx,dy = extra offset of the chroma grid (in steps of 8 pixels)
  typedef List<Layout, 16> Layouts;
  Layouts rank_chroma(bool all = false) const {
    Layouts R;
    List<Layout, 256> L;
    if(P.nc == 1 || P.color == COL_RGB) {
      R.add({1, 1, UPS_REPL, 0, 0});
      return R;
    }
    int bx, by, ww, wh;
    window(bx, by, ww, wh);
    auto add = [&](bool phases) {
      static const int sub[][2] = {{1, 1}, {2, 1}, {1, 2}, {2, 2}, {4, 1}, {1, 4}, {4, 2}, {2, 4}, {4, 4}};
      for(auto &s : sub)
        if(!phases || all || (ox | oy) || (s[0] <= 2 && s[1] <= 2))
          for(int dy = 0; dy < s[1] * 8; dy += 8)
            for(int dx = 0; dx < s[0] * 8; dx += 8) {
              int n = s[0] * s[1];
              if(phases != (dx || dy))
                continue;
              if(P.color == COL_THOR) {
                L.add({s[0], s[1], n > 1 ? int(UPS_THOR) : int(UPS_REPL), dx, dy});
                continue;
              }
              if(P.color >= COL_FFC && !phases && s[1] <= 2 && n <= 4) { // swscale: its filters start at the edge of the image
                if(P.color == COL_FFX && n > 1)
                  L.add({s[0], s[1], UPS_SWF, 0, 0});
                if(P.color != COL_FFX && s[0] > 1 && n > 2)
                  L.add({s[0], s[1], UPS_SWH, 0, 0});
              }
              if(half_known())
                continue;
              L.add({s[0], s[1], UPS_REPL, dx, dy});
              if(n == 1 || P.color >= COL_FFS)
                continue;
              if(s[0] <= 2 && s[1] <= 2) {
                L.add({s[0], s[1], UPS_IJG, dx, dy});
                L.add({s[0], s[1], UPS_STB, dx, dy});
              }
              L.add({s[0], s[1], UPS_DCT, dx, dy});
            }
    };
    auto eval = [&](int from) {
      parfor(L.n - from, [&](int i) {
        Layout &k = L[from + i];
        Params Q = P;
        Q.W = ww + k.dx;
        Q.H = wh + k.dy;
        Q.hs = k.hs;
        Q.vs = k.vs;
        Q.ups = k.ups;
        if(bx | by)
          Q.px = bx, Q.py = by, Q.pw = P.W, Q.ph = P.H;
        ObsPlane V, C;
        for(int c = 1; c < 3; c++) {
          size_t v = 0, a = 0;
          double r = 0;
          int pw = cdiv(Q.W, 32) * 32 + 32, ph = cdiv(Q.H, 32) * 32 + 32;
          V.init(pw, ph);
          for(int y = k.dy; y < Q.H; y++)
            for(int x = k.dx; x < Q.W; x++) {
              size_t o = size_t(y) * pw + x, j = size_t(y - k.dy + by) * F[c].w + x - k.dx + bx;
              V.t[o] = F[c].t[j];
              V.wt[o] = F[c].wt[j];
              V.lo[o] = F[c].lo[j];
              V.hi[o] = F[c].hi[j];
            }
          const ObsPlane *B = &C;
          if(k.hs * k.vs == 1) {
            k.a += 1;
            lat(k, Q, V);
            continue;
          }
          if(k.ups == UPS_THOR) {
            deconv(V, Q, C, nullptr, nullptr, &a, &r);
            k.v += r > 0.24 ? double(a) : 0;
            k.a += double(a);
          } else if(k.ups == UPS_REPL) {
            merge(V, k.hs, k.vs, C, &v, &a);
            k.v += double(v);
            k.a += double(a);
          } else if(k.ups == UPS_DCT) {
            if(Q.rh() * Q.rv() == 1)
              B = &V;
            else {
              merge(V, Q.rh(), Q.rv(), C, &v, &a);
              k.v += double(v);
              k.a += double(a);
              if(v * 50 > a)
                continue;
            }
          } else {
            deconv(V, Q, C, nullptr, &v, &a);
            k.v += double(v);
            k.a += double(a);
          }
          if(k.v <= 0.3 * k.a)
            lat(k, Q, *B);
        }
      });
      for(int i = from; i < L.n; i++) {
        Layout &k = L[i];
        if(!from || k.score() > 0.2)
          log("chroma %dx%d %-10s +%d,%d contradictions %.4f evidence %.3f\n", k.hs, k.vs, ups_name[k.ups], k.dx, k.dy, k.rate(), k.ev);
      }
    };
    add(false);
    eval(0);
    double e1 = 0, e2 = 0, er = 0;
    for(auto &k : L) {
      double &e = k.hs * k.vs == 1 ? e1 : e2;
      if(k.score() > e) {
        e = k.score();
        if(k.hs * k.vs > 1)
          er = k.rate();
      }
    }
    // a cropped image, or nothing fits well: try other positions of the chroma grid
    if(all || (ox | oy) || (e1 < 1 && (e2 < 0.5 || er > 0.02))) {
      const int n = L.n;
      add(true);
      eval(n);
    }
    auto take = [&](const Layout *k) {
      if(!k)
        return;
      for(auto &x : R)
        if(x.hs == k->hs && x.vs == k->vs && x.ups == k->ups && x.dx == k->dx && x.dy == k->dy)
          return;
      R.add(*k);
    };
    List<const Layout *, 256> Z;
    for(auto &k : L)
      if(k.score() >= 0)
        Z.add(&k);
    sort(Z.a, Z.n, [](const Layout *a, const Layout *b) { return a->score() != b->score() ? a->score() > b->score() : a < b; });
    // coarse grids also fit every finer one, where they just look like stronger evidence: prefer the coarsest certain one
    double re = Z.n ? Z[0]->score() : 0;
    const Layout *rb = nullptr, *ib = nullptr, *cb = nullptr;
    double i2 = 1;
    for(auto k : Z) {
      bool solid = k->v <= 0.002 * k->a && (k->ups == UPS_REPL ? k->a > 200 : k->ups == UPS_DCT && k->nb >= 20);
      if(k->hs * k->vs == 1 || !solid)
        continue;
      if(k->score() > 0.2 * re && (!rb || k->hs * k->vs > rb->hs * rb->vs))
        rb = k;
      if(!cb || k->hs * k->vs > cb->hs * cb->vs)
        cb = k;
    }
    // steps of 1 leave no lattice to see, but only the right interpolation has (almost) no contradictions
    for(auto k : Z)
      if((k->ups == UPS_IJG || k->ups == UPS_STB || k->ups == UPS_SWF || k->ups == UPS_SWH) && k->a > 200) {
        if(!ib || k->rate() < ib->rate()) {
          if(ib && (ib->hs != k->hs || ib->vs != k->vs || ib->ups != k->ups))
            i2 = ib->rate();
          ib = k;
        } else if(ib->hs != k->hs || ib->vs != k->vs || ib->ups != k->ups)
          i2 = min(i2, k->rate());
      }
    const Layout *first = nullptr;
    for(auto k : Z) {
      bool finer = rb && (k->ups == UPS_REPL || k->ups == UPS_DCT) && rb->hs % k->hs == 0 && rb->vs % k->vs == 0 && k->hs * k->vs < rb->hs * rb->vs;
      if(!finer) {
        first = k;
        break;
      }
    }
    if(re < 0.05)
      for(auto &k : L)
        if(k.hs == 2 && k.vs == 2 && k.v <= 0.001 * k.a && !k.dx && !k.dy) {
          first = &k;
          break;
        } // flat chroma: everything fits
    // moving the chroma grid doesn't change contradictions: without evidence for another position stay at 0,0
    if(ib && (ib->dx | ib->dy) && ib->ev < 0.2)
      for(auto &k : L)
        if(k.hs == ib->hs && k.vs == ib->vs && k.ups == ib->ups && !(k.dx | k.dy) && k.rate() < 1.5 * ib->rate() + 0.001)
          ib = &k;
    bool is = !rb && ib && ib->rate() < 0.03 && ib->rate() < 0.45 * i2;
    if(is && re < 1)
      take(ib);
    if(!rb && re < 0.5 && (!ib || ib->rate() > 0.03))
      take(&L[0]); // everything subsampled is contradicted: not subsampled at all
    take(first);
    if(is || re < 0.05)
      take(ib);
    take(rb);
    take(cb);
    for(auto k : Z) {
      if(R.n >= 12)
        break;
      if(k->score() > 0.05 || k->hs * k->vs == 1)
        take(k);
    }
    if(!R.n)
      take(&L[0]);
    return R;
  }
  template <class Cd> void lat(Cd &k, const Params &Q, const ObsPlane &C) const {
    const Geom &G = get_geom(Q.ibw(1), Q.ibh(1));
    if(G.n > 64) { // energy above the 8 lowest frequencies must be rounding noise only
      double s = 0;
      int n = 0;
      int bw = C.w / G.w, bh = C.h / G.h, step = max(1, bw * bh / 2000);
      for(int i = step / 2; i < bw * bh; i += step) {
        float o[256], D[64];
        double e = 0, l = 0;
        bool ok = true;
        for(int y = 0; y < G.h; y++)
          for(int x = 0; x < G.w; x++) {
            size_t p = size_t(i / bw * G.h + y) * C.w + i % bw * G.w + x;
            ok &= C.wt[p] >= 0.9f;
            o[y * G.w + x] = C.t[p] - 128;
            e += o[y * G.w + x] * o[y * G.w + x];
          }
        if(!ok)
          continue;
        G.fdct(o, D);
        for(int j = 0; j < 64; j++)
          l += D[j] * D[j] * G.nrm;
        if(l - D[0] * D[0] * G.nrm < 20)
          continue;
        s += (e - l) / (G.n - 64);
        n++;
      }
      k.nb += n;
      if(n && s / n > 0.14) {
        k.v = k.a = 1;
        return;
      }
    }
    k.ev += lattice(C, G, sigma_of(1), 0, 0, 500) * 64 / (G.n * Q.rh() * Q.rv() * (Q.ups == UPS_DCT ? 1 : 1)) / 2;
  }

  // ---- quantization tables ----------------------------------------------------------------------------

  // replace a fitted table by an IJG one if that explains the data (almost) as well
  int match_std(Stats S, float sigma, float thr, u16 *q, const double *ll, bool chroma, bool fs, int prefer = 0) const {
    Dens N(sigma);
    double tot = 0;
    int det = 0;
    for(int k = 0; k < 64; k++) {
      tot += ll[k];
      det += q[k] > 0;
    }
    if(g_verbose > 1)
      for(int k = 0; k < 64; k++)
        fprintf(stderr, "%4d:%-6.0f/%-5d%s", q[k], ll[k], S.s[0]->n[k] - Dens::first(S.s[0]->d(k), S.s[0]->n[k], thr), (k & 7) == 7 ? "\n" : " ");
    double bs = -1e30;
    int bq = -1;
    u16 bt[64];
    double sc[400];
    parfor(400, [&](int i) {
      sc[i] = -1e30;
      int ql = 100 - i % 100;
      bool ch = (i / 100 & 1) != 0, bl = i < 200;
      if(ql >= 25 && !bl)
        return;
      u16 t[64];
      std_table(ch ? std_chroma : std_luma, ql, bl, t);
      double loss = 0, hard = 0;
      for(int k = 0; k < 64; k++) {
        if(!q[k] || t[k] == q[k])
          continue;
        double l = 0;
        for(auto p : S)
          l += N.ll(*p, k, eff_step(fs, t[k], k), thr);
        l = max(l, 0.0);
        loss += ll[k] - l;
        if(l < ll[k] / 2)
          hard += ll[k] - l;
        if(loss > tot * 0.05 + 20 || hard > tot * 0.015 + 12)
          return;
      }
      sc[i] = tot - loss - (ch != chroma) * 0.5 - i * 1e-4 + (ql == prefer) * (3 + tot * 0.01);
    });
    for(int i = 0; i < 400; i++)
      if(sc[i] > bs)
        bs = sc[i], bq = i;
    log("table: %d of 64 steps determined, evidence %.1f, best IJG match q%d %.1f\n", det, tot, bq >= 0 ? 100 - bq % 100 : 0, bs);
    if(bq >= 0) {
      std_table((bq / 100 & 1) ? std_chroma : std_luma, 100 - bq % 100, bq < 200, bt);
      if(det && bs > -1e29) {
        memcpy(q, bt, sizeof bt);
        return 100 - bq % 100;
      }
    }
    // custom table: undetermined steps belong to coefficients which are always zero
    char un[64];
    float g[64];
    int md[64];
    for(int k = 0; k < 64; k++)
      un[k] = !q[k];
    guess_q(q, un, g, md);
    for(int k = 0; k < 64; k++)
      if(un[k])
        q[k] = u16(md[k] ? md[k] : iclamp(int(exp(g[k]) + 0.5), 1, 255));
    return det ? 0 : -1;
  }

  void find_quant() {
    for(int c = 0; c < P.nc; c++)
      c ? comp_obs(c, O[c]) : O[0].copy(F[0]);
    Stat st[4], *S[4];
    for(int i = 0; i < 4; i++)
      S[i] = &st[i], S[i]->use(stat_mem(i), MAX_STAT);
    dcb = 0;
    for(int c = 0; c < P.nc; c++)
      gather(O[c], geom(c), *S[c]);
    auto fit = [&](Stats s, u16 *q, double *ll, float &sg, bool fs) {
      double t = 0, t2 = 0;
      sg = sigma_of(0);
      fit_q(s, sg, sg * 3.4f, q, ll, fs);
      for(int k = 0; k < 64; k++)
        t += ll[k];
      u16 q2[64];
      double l2[64];
      float s2 = sg * 2.2f;
      fit_q(s, s2, s2 * 3.4f, q2, l2, fs);
      for(int k = 0; k < 64; k++)
        t2 += l2[k];
      if(t2 > t * 1.1 + 5) {
        memcpy(q, q2, sizeof q2);
        memcpy(ll, l2, sizeof l2);
        sg = s2;
        t = t2;
      }
      return t;
    };
    double ll[64];
    float sg;
    evidence = fit(S[0], P.q[0], ll, sg, false);
    fast = false;
    if(color_idct(P.color) < 0) {
      u16 q2[64];
      double l2[64];
      float s2;
      double e = fit(S[0], q2, l2, s2, true);
      log("evidence for plain steps %.1f, scaled steps %.1f\n", evidence, e);
      if(e > evidence * 1.002 + 2) {
        fast = true;
        evidence = e;
        sg = s2;
        memcpy(P.q[0], q2, sizeof q2);
        memcpy(ll, l2, sizeof l2);
        gather(O[0], geom(0), *S[3], MAX_GATHER, 4);
        e = fit(S[3], q2, l2, s2, true);
        log("evidence with truncation %.1f\n", e);
        if(e > evidence) {
          evidence = e;
          sg = s2;
          memcpy(P.q[0], q2, sizeof q2);
          memcpy(ll, l2, sizeof l2);
          swap(S[0], S[3]);
          dcb = 4;
          for(int c = 1; c < P.nc; c++)
            if(fast_of(c))
              gather(O[c], geom(c), *S[c], MAX_GATHER, 4);
        }
      }
    }
    if(S[0]->blocks)
      evidence /= S[0]->blocks;
    if(P.color == COL_RGB) {
      double lr[3];
      u16 qa[3][64];
      double la[3][64];
      float s3[3];
      for(int c = 0; c < 3; c++)
        lr[c] = fit(S[c], qa[c], la[c], s3[c], fast);
      double all = fit({S[0], S[1], S[2]}, P.q[0], ll, sg, fast);
      if(all >= (lr[0] + lr[1] + lr[2]) * 0.98 - 5) {
        quality[0] = match_std({S[0], S[1], S[2]}, sg, sg * 3.4f, P.q[0], ll, false, fast);
        for(int c = 1; c < 3; c++)
          memcpy(P.q[c], P.q[0], sizeof P.q[0]), quality[c] = quality[0];
      } else
        for(int c = 0; c < 3; c++) {
          memcpy(P.q[c], qa[c], sizeof qa[c]);
          quality[c] = match_std(S[c], s3[c], s3[c] * 3.4f, P.q[c], la[c], false, fast);
        }
    } else {
      quality[0] = match_std(S[0], sg, sg * 3.4f, P.q[0], ll, false, fast);
      if(P.nc == 3) {
        double l1, l2, l3;
        u16 q1[64], q2[64], q3[64];
        double a1[64], a2[64], a3[64];
        float s1, s2, s3;
        bool fs = fast_of(1);
        l1 = fit(S[1], q1, a1, s1, fs);
        l2 = fit(S[2], q2, a2, s2, fs);
        l3 = fit({S[1], S[2]}, q3, a3, s3, fs);
        if(l3 >= (l1 + l2) * 0.98 - 5) {
          quality[1] = quality[2] = match_std({S[1], S[2]}, s3, s3 * 3.4f, q3, a3, true, fs, quality[0]);
          memcpy(P.q[1], q3, sizeof q3);
          memcpy(P.q[2], q3, sizeof q3);
        } else {
          quality[1] = match_std(S[1], s1, s1 * 3.4f, q1, a1, true, fs, quality[0]);
          quality[2] = match_std(S[2], s2, s2 * 3.4f, q2, a2, true, fs, quality[0]);
          memcpy(P.q[1], q1, sizeof q1);
          memcpy(P.q[2], q2, sizeof q2);
        }
        if(quality[1] < 0) {
          std_table(std_chroma, quality[0] > 0 ? quality[0] : 75, true, P.q[1]);
          memcpy(P.q[2], P.q[1], sizeof P.q[1]);
        }
      }
    }
    if(quality[0] < 0)
      std_table(std_luma, 75, true, P.q[0]);
    const Dens N(sg);
    for(int c = 0; c < P.nc; c++)
      for(int k = 0; k < 64; k++)
        conf[c][k] = quality[c] > 0 ? 1e9 : N.ll(*S[c], k, eff_step(fast_of(c), P.q[c][k], k), sg * 3.4f);
  }

  // Second look at quantizer steps without solid evidence: decode the unsolved blocks with these
  // coefficients left real-valued and fit the step to the estimates.
  bool requant(int c0, int c1) {
    char fr[64];
    int nf = 0;
    for(int k = 0; k < 64; k++) {
      double e = 0;
      for(int c = c0; c <= c1; c++)
        e += max(0.0, conf[c][k]);
      nf += fr[k] = e < 7;
    }
    if(!nf)
      return false;
    Stat S;
    S.use(stat_mem(0), MAX_STAT);
    for(int c = c0; c <= c1; c++) {
      const Geom &G = geom(c);
      Solver V = solver(c);
      memcpy(V.pv, pv[c], sizeof V.pv);
      for(int k = 0; k < 64; k++)
        if(fr[k])
          V.pv[k] = max(V.pv[k], 400.f);
      int bw = P.bw(c), n = min(unsolved[c], int(MAX_UNS));
      static float mu[MAX_UNS][64];
      static bool ok[MAX_UNS];
      parfor(n, [&](int j) {
        int i = uns[c][j];
        Obs o;
        O[c].block(i % bw * G.w, i / bw * G.h, G.w, G.h, o);
        int kn = 0;
        for(int x = 0; x < G.n; x++)
          kn += o.wt[x] >= 0.9f;
        if(!(ok[j] = kn >= G.n * 5 / 8))
          return;
        s16 t[64];
        V.kbest(o, t, 16, 1.f, nullptr, fr, mu[j]);
      });
      for(int j = 0; j < n; j++)
        if(ok[j])
          for(int k = 0; k < 64; k++)
            if(fr[k] && fabsf(mu[j][k]) > 0.6f)
              S.add(k, fabsf(mu[j][k]));
    }
    S.done(false);
    u16 q[64];
    double ll[64];
    float g[64];
    int md[64];
    guess_q(P.q[c0], fr, g, md);
    fit_q(&S, 0.5f, 2.0f, q, ll, fast_of(c0), g, md);
    bool ch = false;
    for(int k = 0; k < 64; k++)
      if(fr[k] && q[k])
        for(int c = c0; c <= c1; c++)
          if(ll[k] > conf[c][k]) {
            log("plane %d: step at %d,%d %d -> %d (evidence %.1f)\n", c, k >> 3, k & 7, P.q[c][k], q[k], ll[k]);
            ch |= P.q[c][k] != q[k];
            P.q[c][k] = q[k];
            conf[c][k] = ll[k];
          }
    return ch;
  }

  // ---- IDCT flavour -------------------------------------------------------------------------------------

  Solver solver(int c) const {
    Solver S(geom(c), c && P.ups == UPS_DCT && P.hs * P.vs > 1 ? int(IDCT_SLOW) : P.idct, P.q[c]);
    if(P.color <= COL_RGB)
      S.half_open();
    return S;
  }

  void find_idct() {
    if(color_idct(P.color) >= 0) {
      P.idct = color_idct(P.color);
      return;
    }
    if(want_idct >= 0) {
      P.idct = want_idct;
      return;
    }
    // blocks without any uncertainty, in all planes which are not interpolated: every step-th of them
    struct Bl {
      int c, i;
    };
    enum { MAX_BL = 120000 };
    static Bl bl[MAX_BL];
    const int planes = P.nc == 3 && P.ups != UPS_DCT && !interp() ? 3 : 1;
    size_t full = 0, step = 1, m = 0;
    bool weak = false;
    auto pick = [&](size_t lim) { // about lim of them, the number is m <= 2*lim
      step = max<size_t>(1, full / lim);
      m = (full + step - 1) / step;
      size_t n = 0;
      for(int c = 0; c < planes; c++) {
        const ObsPlane &A = O[c];
        const int bw = A.w / 8, bh = A.h / 8;
        for(int i = 0; i < bw * bh; i++)
          if(weak ? A.content(i % bw * 8, i / bw * 8, 8, 8) >= 40 : A.known(i % bw * 8, i / bw * 8, 8, 8)) {
            if(full && n % step == 0)
              bl[n / step] = {c, i};
            n++;
          }
      }
      full = n;
    };
    int clean = 0; // without clipped samples
    for(int c = 0; c < planes; c++)
      for(int i = 0, bw = O[c].w / 8; i < bw * (O[c].h / 8) && clean < 16; i++) {
        int k;
        clean += O[c].content(i % bw * 8, i / bw * 8, 8, 8, &k) && k == 64;
      }
    weak = clean < 16; // then only the solver can tell
    pick(1);           // counts them
    double sc[IDCT_N] = {}, mx = 0;
    int b = weak ? P.idct : 0;
    List<int, IDCT_N> cand;
    for(int pass = 0; pass < 2 && !weak; pass++) {
      pick(pass ? MAX_BL / 2 : 3000);
      for(int id = 0; id < IDCT_N; id++) {
        if(id == IDCT_THOR && P.color > COL_RGB)
          continue;
        if(pass && sc[id] < mx - 0.02)
          continue;
        P.idct = id;
        const Solver S[3] = {solver(0), solver(min(1, P.nc - 1)), solver(min(2, P.nc - 1))};
        size_t ok = 0;
        parfor(int(m), [&](int j) {
          const Bl q = bl[j];
          const ObsPlane &A = O[q.c];
          int bw = A.w / 8;
          Obs o;
          s16 c[64];
          A.block(q.i % bw * 8, q.i / bw * 8, 8, 8, o);
          add_to(ok, 64 - S[q.c].direct(o, c, 2));
        });
        sc[id] = m ? double(ok) / double(m) / 64 : 0;
      }
      mx = 0;
      for(double v : sc)
        mx = max(mx, v);
    }
    for(int id = 0; id < IDCT_N; id++) {
      log("idct %-10s %.5f\n", idct_name[id], sc[id]);
      if(sc[id] > sc[b] + 1e-9)
        b = id;
      if(sc[id] >= mx - 0.004 && !(id == IDCT_THOR && P.color > COL_RGB))
        cand.add(id);
    }
    if(m && cand.n > 1 && mx < 0.995) { // small steps: simple rounding is not reliable, count blocks solved by a short search
      double be = -1;
      for(int deep = weak; deep < 2 && be < 0.5; deep++) {
        be = -1;
        pick(deep ? 300 : 2500);
        for(int id : cand) {
          P.idct = id;
          const Solver S[3] = {solver(0), solver(min(1, P.nc - 1)), solver(min(2, P.nc - 1))};
          size_t ok = 0;
          parfor(int(m), [&](int j) {
            const Bl q = bl[j];
            const ObsPlane &A = O[q.c];
            int bw = A.w / 8;
            Obs o;
            s16 c[64];
            A.block(q.i % bw * 8, q.i / bw * 8, 8, 8, o);
            add_to(ok, !S[q.c].direct(o, c, 2) || !(deep ? S[q.c].hard(o, c, 0) : S[q.c].dfs(o, c, 500)));
          });
          sc[id] = double(ok) / double(m);
          log("idct %-10s solves %.4f of the blocks\n", idct_name[id], sc[id]);
          if(sc[id] > be + 1e-9)
            be = sc[id], b = id;
        }
      }
      int n = 0;
      for(int id : cand)
        if(sc[id] > be - 0.01)
          cand[n++] = id;
      cand.n = n;
    }
    if(interp() && cand.n > 1) { // flavours which only differ in rounding of ties: let the chroma decide
      double be = 1e30;
      for(int c = 1; c < 3; c++)
        deconv(F[c], P, O[c]);
      for(int id : cand) {
        P.idct = id;
        double e = (1 - sc[id]) * double(full) * 64;
        for(int c = 1; c < 3; c++) {
          Plane &C = g_work.C, &U = g_work.U[c];
          K[c].clear();
          solve(c, 0, nullptr, true);
          decode_plane(P, c, K[c], C);
          upsample(P, C, P.cw(c), P.ch(c), U);
          e += double(contradictions(c, U, nullptr));
          K[c].clear();
        }
        log("idct %-10s %.0f contradictions\n", idct_name[id], e);
        if(e < be - 0.5)
          be = e, b = id;
      }
    }
    P.idct = b;
    idcts = cand;
  }

  // known samples of F[c] the upsampled plane U does not reproduce; fl = flags of the blocks around them
  size_t contradictions(int c, const Plane &U, BlockSet *fl) const {
    const ObsPlane &A = F[c];
    const int cf = chroma_frac(P.color), rr = P.ups == UPS_SWF || P.ups == UPS_SWH ? 3 : 1;
    const float fs = 1.0f / float(1 << cf), e = cf == 4 ? 0.02f : cf ? 1e-4f : 0.f;
    int bw = P.bw(c), bh = P.bh(c);
    size_t m = 0;
    if(fl)
      fl->clear(size_t(bw) * bh);
    for(int y = oy; y < P.H; y++)
      for(int x = ox; x < P.W; x++) {
        size_t p = size_t(y) * A.w + x;
        if(A.wt[p] <= 0)
          continue;
        float u = float(U.row(y)[x]) * fs;
        if(u >= A.lo[p] - e && u <= A.hi[p] + e)
          continue;
        m++;
        if(fl)
          for(int dy = -rr; dy <= rr; dy += rr)
            for(int dx = -rr; dx <= rr; dx += rr)
              fl->add(size_t(iclamp((y + dy) / (8 * P.vs), 0, bh - 1)) * bw + iclamp((x + dx) / (8 * P.hs), 0, bw - 1));
      }
    return m;
  }

  // share of (a sample of) the fully known blocks of plane c which can be solved with the current parameters
  double solvable(int c, int lim = 300) const {
    const ObsPlane &A = O[c];
    const Geom &G = geom(c);
    Solver S = solver(c);
    int bw = A.w / G.w, bh = A.h / G.h;
    int full = 0, m = 0, sel[300];
    for(int i = 0; i < bw * bh; i++)
      full += A.known(i % bw * G.w, i / bw * G.h, G.w, G.h);
    if(full < 16)
      return 1;
    lim = min(min(lim, 300), full);
    for(int i = 0, j = 0; m < lim; i++)
      if(A.known(i % bw * G.w, i / bw * G.h, G.w, G.h) && j++ == int(size_t(m) * full / lim))
        sel[m++] = i;
    size_t ok = 0;
    parfor(m, [&](int j) {
      int i = sel[j];
      Obs o;
      s16 k[64];
      A.block(i % bw * G.w, i / bw * G.h, G.w, G.h, o);
      add_to(ok, !S.direct(o, k) || !S.hard(o, k, 0));
    });
    return double(ok) / double(m);
  }
  // The statistics need blocks without clipped samples, but there may be next to none: text on a white background.
  // Then see which standard table solves most of the blocks. Returns false if there's no need or none of them does
  bool try_tables(int c) {
    const ObsPlane &A = O[c];
    const Geom &G = geom(c);
    const int bw = A.w / G.w, bh = A.h / G.h;
    enum { LIM = 64, MIN = 8, FEW = 100 };
    // number of samples which are known and not clipped; 0: many unknown ones, or it's flat (fits every table)
    auto kind = [&](int i) {
      int full;
      return A.content(i % bw * G.w, i / bw * G.h, G.w, G.h, &full) < G.n * 5 / 8 ? 0 : full;
    };
    int hist[257] = {}, num = 0, least = G.n, m = 0, sel[LIM];
    for(int i = 0; i < bw * bh; i++)
      hist[kind(i)]++;
    for(int i = 1; i < G.n; i++)
      num += hist[i];
    if(num < MIN || hist[G.n] >= FEW || hist[G.n] > num)
      return false;
    for(num = hist[least]; num < LIM && least > 1;) // the ones with the fewest clipped samples
      num += hist[--least];
    const int lim = min(num, int(LIM));
    for(int i = 0, j = 0; m < lim; i++)
      if(kind(i) >= least && j++ == int(size_t(m) * num / lim))
        sel[m++] = i;
    const int c1 = c || P.color == COL_RGB ? P.nc - 1 : 0;
    u16 old[3][64];
    memcpy(old, P.q, sizeof old);
    auto set = [&](int ql) {
      for(int j = c; j <= c1; j++)
        std_table(c ? std_chroma : std_luma, ql, true, P.q[j]);
    };
    // about the number of bits per block for coefficients and wrong samples: with small steps many blocks have a
    // solution, but an expensive one. Every step-th block is used
    auto score = [&](int step) {
      const Solver V = solver(c);
      size_t bits = 0;
      const int n = cdiv(m, step);
      parfor(n, [&](int j) {
        const int i = sel[j * step];
        Obs o;
        s16 k[64];
        A.block(i % bw * G.w, i / bw * G.h, G.w, G.h, o);
        if(V.direct(o, k))
          V.hard(o, k, -1);
        add_to(bits, V.bits(o, k));
      });
      return double(bits) / n;
    };
    log("plane %d: %d blocks with %d+ unclipped samples\n", c, num, least);
    double s0 = score(1);
    if(hint_quality[c != 0] > 0 && hint_quality[c != 0] != std_quality(P.q[c], c)) { // from the window
      set(hint_quality[c != 0]);
      const double s = score(1);
      if(s <= s0)
        s0 = s, memcpy(old, P.q, sizeof old);
      else
        memcpy(P.q, old, sizeof old);
    }
    double sc[101] = {};
    for(int q = 1; q <= 100; q++) {
      set(q);
      sc[q] = score(4);
    }
    int best = 0;
    double bs = s0 * 0.98;       // no change without a reason
    for(int k = 0; k < 5; k++) { // the best ones again with all blocks
      int b = 1;
      for(int q = 2; q <= 100; q++)
        if(sc[q] < sc[b])
          b = q;
      sc[b] = 1e30;
      set(b);
      const double s = score(1);
      log("plane %d: quality %d needs %.1f bits per block (%.1f before)\n", c, b, s, s0);
      if(s < bs)
        bs = s, best = b;
    }
    if(best)
      set(best);
    else {
      memcpy(P.q, old, sizeof old);
      best = std_quality(P.q[c], c);
      if(!best)
        return false;
    }
    for(int j = c; j <= c1; j++) {
      quality[j] = best;
      for(double &v : conf[j])
        v = 1e9;
    }
    if(!c && P.color >= COL_YCC6 && quality[1] < 0) // no evidence for chroma at all: most likely the same quality
      for(int j = 1; j < 3; j++) {
        std_table(std_chroma, best, true, P.q[j]);
        for(double &v : conf[j]) // requant() needs more than that to change it
          v = 6;
      }
    return true;
  }
  // A JPEG recompressed with much smaller steps still shows the lattice of its previous life. If the fitted
  // tables do not work out, see if all steps = 1 do.
  void check_quant(int from, int to) {
    for(int c = from; c < min(to, P.color >= COL_YCC6 ? 2 : 1); c++) {
      double a = solvable(c);
      log("plane %d: %.3f of the blocks solvable\n", c, a);
      if(a > (hint_ones[c] ? 0.8 : 0.3) && !want_ones[c])
        continue;
      int c0 = c, c1 = c || P.color == COL_RGB ? P.nc - 1 : 0;
      u16 t[3][64];
      memcpy(t, P.q, sizeof t);
      for(int j = c0; j <= c1; j++)
        for(int k = 0; k < 64; k++)
          P.q[j][k] = 1;
      double b = solvable(c);
      log("plane %d: %.3f with all steps 1\n", c, b);
      if(b < a * 1.3 + 0.02 && !want_ones[c]) {
        memcpy(P.q, t, sizeof t);
        continue;
      }
      for(int j = c0; j <= c1; j++) {
        quality[j] = 100;
        for(int k = 0; k < 64; k++)
          conf[j][k] = 1e9;
      }
    }
  }

  // ---- coefficients -----------------------------------------------------------------------------------------

  bool inside(int c, int bx, int by) const {
    int w = P.ibw(c), h = P.ibh(c);
    int cw = c ? cdiv(P.W, P.rh()) : P.W, ch = c ? cdiv(P.H, P.rv()) : P.H;
    if(c && P.ups != UPS_DCT)
      cw = P.cw(c), ch = P.ch(c);
    return bx * w < cw && by * h < ch;
  }

  // solve all (or the flagged) blocks of a component; returns number of unsolved blocks
  int solve(int c, int eff, const BlockSet *only = nullptr, bool quick = false) {
    const Geom &G = geom(c);
    Solver S = solver(c);
    int bw = P.bw(c), bh = P.bh(c), n = bw * bh;
    bool first = !K[c].d.n;
    if(first)
      K[c].init(bw, bh);
    static bool st[MAX_BLOCKS * MAX_BLOCKS]; // unsolved blocks
    parfor(n, [&](int i) {
      int bx = i % bw, by = i / bw;
      st[i] = false;
      if(!inside(c, bx, by))
        return;
      if(only && !only->has(i))
        return;
      Obs o;
      O[c].block(bx * G.w, by * G.h, G.w, G.h, o);
      s16 t[64];
      s16 *k = K[c].at(bx, by);
      int e = S.direct(o, t);
      int f = first ? 1 << 30 : S.check(o, k);
      if(e < f)
        memcpy(k, t, sizeof t);
      else
        e = f;
      st[i] = e != 0;
    });
    if(first) { // prior from the blocks that came out exactly
      double v[64] = {};
      double m = 0;
      for(int i = 0; i < n; i++)
        if(!st[i]) {
          const s16 *k = &K[c].d[size_t(i) * 64];
          for(int j = 0; j < 64; j++)
            v[j] += double(k[j]) * k[j];
          m++;
        }
      for(int j = 0; j < 64; j++) {
        double q = P.q[c][j];
        pv[c][j] = float((v[j] + 0.05) / (m + 1) * q * q + 0.01 * q * q);
      }
    }
    memcpy(S.pv, pv[c], sizeof S.pv);
    int un = 0;
    for(int i = 0; i < n; i++)
      un += st[i];
    if(un > 1000 && !quick) { // don't waste time if the parameters are wrong: try some of them first
      enum { TRY = 192 };
      int sel[TRY], m = 0;
      for(int i = 0, j = 0; m < TRY; i++)
        if(st[i] && j++ == int(size_t(m) * un / TRY))
          sel[m++] = i;
      size_t ok = 0;
      parfor(m, [&](int j) {
        int i = sel[j], bx = i % bw, by = i / bw;
        Obs o;
        O[c].block(bx * G.w, by * G.h, G.w, G.h, o);
        st[i] = S.hard(o, K[c].at(bx, by), min(eff, 0)) != 0;
        add_to(ok, !st[i]);
      });
      if(ok * 20 < TRY) {
        log("plane %d: no luck with %d of %d blocks, giving up\n", c, m - int(ok), m);
        quick = true;
      }
    }
    if(!quick && un)
      parfor(n, [&](int i) {
        if(!st[i])
          return;
        int bx = i % bw, by = i / bw;
        Obs o;
        O[c].block(bx * G.w, by * G.h, G.w, G.h, o);
        st[i] = S.hard(o, K[c].at(bx, by), eff) != 0;
      });
    un = 0;
    for(int i = 0; i < n; i++)
      if(st[i]) {
        if(un < MAX_UNS)
          uns[c][un] = i;
        un++;
      }
    return unsolved[c] = un;
  }

  bool interp() const { return P.nc == 3 && P.ups != UPS_DCT && ups_interpolates(P.ups, P.hs, P.vs); }

  // (re)solve chroma plane c from F[c]; with interpolating upsamplers only blocks touching contradicting pixels
  // get the full treatment. U = resulting full-resolution plane
  void solve_chroma(int c, int eff, const BlockSet *only, Plane &U) {
    Plane &C = g_work.C;
    if(!interp()) {
      comp_obs(c, O[c]);
      int a = solve(c, eff, only);
      if(!only)
        log("plane %d: %d of %d blocks unsolved\n", c, a, P.bw(c) * P.bh(c));
      decode_plane(P, c, K[c], C);
      upsample(P, C, P.cw(c), P.ch(c), U);
      return;
    }
    if(!K[c].d.n) {
      deconv(F[c], P, O[c]);
      solve(c, 0, nullptr, true);
    }
    size_t last = ~size_t(0);
    Coefs &best = g_best[3];
    BlockSet &fl = g_wrong[3];
    for(int it = 0; it < 4; it++) {
      decode_plane(P, c, K[c], C);
      upsample(P, C, P.cw(c), P.ch(c), U);
      int bw = P.bw(c), bh = P.bh(c);
      size_t m = contradictions(c, U, &fl);
      int nf = 0;
      for(int i = 0; i < bw * bh; i++)
        nf += fl.has(i);
      log("plane %d: %zu chroma contradictions in %d of %d blocks\n", c, m, nf, bw * bh);
      if(m < last) {
        last = m;
        best.copy(K[c]);
      } else if(m > last) {
        K[c].swap(best);
        decode_plane(P, c, K[c], C);
        upsample(P, C, P.cw(c), P.ch(c), U);
        break;
      } else
        break;
      if(!m || it == 3 || (it && nf * 2 > bw * bh && m * 100 > size_t(P.W) * P.H * 8))
        break; // (nearly) everything wrong: these are not the right parameters
      deconv(F[c], P, O[c], &C);
      solve(c, it ? eff : 0, &fl);
    }
  }

  // luma intervals given the decoded chroma
  void luma_obs(const Plane *U) {
    ObsPlane &A = O[0];
    parfor(H0, [&](int y0) {
      int y = y0 + oy;
      const byte *s = px + size_t(y0) * W0 * 3;
      size_t i = size_t(y) * A.w + ox;
      const int *ub = U[1].row(y) + ox, *ur = U[2].row(y) + ox;
      const YccInv *yi = inv_of(y);
      const bool hk = half_known() && !yi;
      const int fs = yi ? chroma_frac(P.color) : 0;
      static const ColorTab T0{};
      for(int x = 0; x < W0; x++, s += 3, i++) {
        float lo = -INF, hi = INF;
        if((yi || (hk && F[0].hi[i] - F[0].lo[i] < 1.5f)) && F[0].wt[i] >= 0.9f) {
          A.exact(i, F[0].t[i], true);
          continue;
        }
        if(yi || hk) {
          int l = -9999, h = 9999, d[3];
          if(hk)
            ycc2rgb(P.color, T0, 0, ub[x], ur[x], d);
          else
            d[0] = yi->dr[ur[x] >> fs], d[1] = yi->dg(ub[x] >> fs, ur[x] >> fs), d[2] = yi->db[ub[x] >> fs];
          for(int c = 0; c < 3; c++) {
            int v = s[c];
            if(v > 0)
              l = max(l, v - d[c]);
            if(v < 255)
              h = min(h, v - d[c]);
          }
          if(l > h || h < 0 || l > 255) {
            if(F[0].wt[i] >= 0.9f)
              A.exact(i, F[0].t[i], true);
            else
              A.soft(i, F[0].t[i], 0.05f);
            continue;
          }
          lo = l <= 0 ? -INF : l - 0.5f;
          hi = h >= 255 ? INF : h + 0.5f;
        } else {
          int cb = ub[x] - 2048, cr = ur[x] - 2048, d[3] = {cr * 11485, -cb * 2819 - cr * 5850, cb * 14516}, l = -(1 << 20), h = 1 << 20; // exact bounds in 1/16 steps
          for(int c = 0; c < 3; c++) {
            int v = s[c];
            if(v > 0)
              l = max(l, (v * 131072 - 65536 - d[c] + 8191) >> 13);
            if(v < 255)
              h = min(h, ((v + 1) * 131072 - 65536 - d[c] - 1) >> 13);
          }
          if(l > h) {
            A.t[i] = F[0].t[i];
            A.wt[i] = F[0].wt[i];
            A.lo[i] = F[0].lo[i];
            A.hi[i] = F[0].hi[i];
            continue;
          }
          if(l > -(1 << 20))
            lo = (l - 0.5f) / 16;
          if(h < (1 << 20))
            hi = (h + 0.5f) / 16;
        }
        A.lo[i] = lo;
        A.hi[i] = hi;
        if(lo > -INF && hi < INF) {
          A.t[i] = (lo + hi) / 2;
          A.wt[i] = hi - lo < 1.07f ? 1.f : 0.8f;
        } else if(lo > -INF)
          A.t[i] = max(lo + 0.5f, 255.f), A.wt[i] = 0.5f;
        else if(hi < INF)
          A.t[i] = min(hi - 0.5f, 0.f), A.wt[i] = 0.5f;
        else
          A.t[i] = 128, A.wt[i] = 0;
      }
    });
  }

  // full-resolution chroma intervals given decoded luma and the other chroma component
  void chroma_obs(const Plane *U) {
    parfor(H0, [&](int y0) {
      int y = y0 + oy;
      const byte *s = px + size_t(y0) * W0 * 3;
      size_t i = size_t(y) * F[1].w + ox;
      const int *uy = U[0].row(y) + ox, *ub = U[1].row(y) + ox, *ur = U[2].row(y) + ox;
      const YccInv *yi = inv_of(y);
      const int fs = yi ? chroma_frac(P.color) : 0;
      for(int x = 0; x < W0; x++, s += 3, i++) {
        if(yi) {
          if(F[1].wt[i] >= 0.9f)
            continue;
          int Y = uy[x];
          for(int c = 1; c < 3; c++) {
            const int *d = c == 1 ? yi->db : yi->dr;
            int v = s[c == 1 ? 2 : 0], g = s[1];
            int l = 0, h = 255;
            while(l < 256 && v > 0 && Y + d[l] < v)
              l++;
            while(h >= 0 && v < 255 && Y + d[h] > v)
              h--;
            auto G = [&](int k) { return iclamp(Y + (c == 1 ? yi->dg(k, ur[x] >> fs) : yi->dg(ub[x] >> fs, k)), 0, 255); };
            while(l <= h && G(l) > g)
              l++;
            while(h >= l && G(h) < g)
              h--;
            if(l > h) {
              F[c].soft(i, F[c].t[i], 0.05f);
              continue;
            }
            if(l == h) {
              F[c].exact(i, float(l), true);
              if(F[c].wt[i] >= 0.9f)
                F[c].wt[i] = 0.95f;
            } else {
              F[c].lo[i] = l <= 0 ? -INF : l - 0.5f;
              F[c].hi[i] = h >= 255 ? INF : h + 0.5f;
              F[c].t[i] = min(max(F[c].t[i], float(l)), float(h));
              F[c].wt[i] = 0.5f;
            }
          }
        } else if(half_known()) {
          const int Y = uy[x], f = chroma_frac(P.color), cb = ub[x] - (128 << f), cr = ur[x] - (128 << f);
          const float sc = 1.0f / float(1 << f);
          for(int c = 1; c < 3; c++) {
            const int k = c == 1 ? 14516 : 11485, kg = c == 1 ? -2819 : -5850, v = s[c == 1 ? 2 : 0], g = s[1];
            int l = -(1 << 20), h = 1 << 20;
            const long long r = f == 9 ? 1 << 21 : 0, rg = f == 9 ? r + (c == 1 ? cr * -5850ll : cb * -2819ll) : 0;
            const int gy = f == 9 ? Y : Y + (c == 1 ? (cr * -5850) >> 16 : (cb * -2819) >> 16), sh = f == 9 ? 22 : 16, B = 1 << 12;
            bound(v > 0 ? v - Y : -B, v < 255 ? v - Y : B, k, r, sh, l, h);
            bound(g > 0 ? g - gy : -B, g < 255 ? g - gy : B, kg, rg, sh, l, h);
            if(l > h)
              continue;
            const bool a = l > -(1 << 15), b = h < (1 << 15);
            F[c].lo[i] = a ? (l - 0.5f) * sc + 128 : -INF;
            F[c].hi[i] = b ? (h + 0.5f) * sc + 128 : INF;
            if(a && b && float(h - l) * sc < 1.5f)
              F[c].t[i] = (F[c].lo[i] + F[c].hi[i]) / 2, F[c].wt[i] = 1;
            else
              F[c].t[i] = min(max(F[c].t[i], F[c].lo[i]), F[c].hi[i]), F[c].wt[i] = 0.5f;
          }
        } else {
          int Y = uy[x] * 8192 + 65536, cb = ub[x] - 2048, cr = ur[x] - 2048;
          for(int c = 1; c < 3; c++) {
            int k = c == 1 ? 14516 : 11485, kg = c == 1 ? 2819 : 5850, go = Y - (c == 1 ? cr * 5850 : cb * 2819), v = s[c == 1 ? 2 : 0], g = s[1], l = -(1 << 20), h = 1 << 20;
            auto fl = [](long long a, int b) { return int(a >= 0 ? a / b : -((-a + b - 1) / b)); };
            if(v > 0)
              l = -fl(-(v * 131072ll - Y), k);
            if(v < 255)
              h = fl((v + 1) * 131072ll - 1 - Y, k);
            if(g < 255)
              l = max(l, -fl(-(go - (g + 1) * 131072ll + 1), kg));
            if(g > 0)
              h = min(h, fl(go - g * 131072ll, kg));
            if(l > h)
              continue;
            float lo = l > -(1 << 20) ? (l - 0.5f) / 16 + 128 : -INF, hi = h < (1 << 20) ? (h + 0.5f) / 16 + 128 : INF;
            F[c].lo[i] = lo;
            F[c].hi[i] = hi;
            if(lo > -INF && hi < INF)
              F[c].t[i] = (lo + hi) / 2, F[c].wt[i] = 1;
            else
              F[c].t[i] = min(max(F[c].t[i], lo), hi), F[c].wt[i] = 0.5f;
          }
        }
      }
    });
  }

  void planes(Plane *U) const {
    Plane &C = g_work.C;
    for(int c = 0; c < P.nc; c++) {
      decode_plane(P, c, K[c], c ? C : U[0]);
      if(c)
        upsample(P, C, P.cw(c), P.ch(c), U[c]);
    }
  }

  // number of wrong samples; fl: blocks with wrong pixels
  size_t compare(const Plane *U, BlockSet *fl) {
    render(P, U, pred);
    static bool row[MAX_SIZE]; // rows with any
    size_t s = 0;
    auto rows = [&](int y, const byte *&a, const byte *&b) { a = px + size_t(y) * W0 * nc, b = &pred[(size_t(y + oy) * P.W + ox) * nc]; };
    parfor(H0, [&](int y) {
      const byte *a, *b;
      rows(y, a, b);
      int m = 0;
      for(int i = 0; i < W0 * nc; i++)
        m += a[i] != b[i];
      row[y] = m != 0;
      add_to(s, m);
    });
    if(fl)
      for(int c = 0; c < P.nc; c++) {
        int bw = P.bw(c), bh = P.bh(c);
        fl[c].clear(size_t(bw) * bh);
        int sx = c ? 8 * P.hs : 8, sy = c ? 8 * P.vs : 8;
        int mg = c && P.hs * P.vs > 1 && P.ups != UPS_DCT && P.ups != UPS_REPL ? P.ups == UPS_SWF || P.ups == UPS_SWH ? 3 : 1 : 0;
        for(int y = 0; y < H0; y++) {
          if(!row[y])
            continue;
          const byte *a, *b;
          rows(y, a, b);
          for(int x = 0; x < W0; x++) {
            if(!memcmp(a + x * nc, b + x * nc, nc))
              continue;
            for(int dy = -mg; dy <= mg; dy++)
              for(int dx = -mg; dx <= mg; dx++) {
                int X = x + ox + dx, Y = y + oy + dy;
                if(X < 0 || Y < 0 || X >= P.W || Y >= P.H)
                  continue;
                fl[c].add(size_t(Y / sy) * bw + X / sx);
              }
          }
        }
      }
    return s;
  }

  void solve_all() {
    P.W = ox + W0;
    P.H = oy + H0;
    Plane *U = g_work.U;
    const bool ycc = P.color >= COL_YCC6;
    if(ycc) {
      for(int c = 1; c < 3; c++)
        solve_chroma(c, effort, nullptr, U[c]);
      bool same = !memcmp(P.q[1], P.q[2], sizeof P.q[1]), ch = same ? requant(1, 2) : requant(1, 1) | int(requant(2, 2));
      for(int r = 0; ch && r < 3; r++) {
        for(int c = 1; c < 3; c++)
          solve_chroma(c, effort, nullptr, U[c]);
        ch = same ? requant(1, 2) : requant(1, 1) | int(requant(2, 2));
      }
      luma_obs(U);
    }
    const int e0 = P.color == COL_THOR || P.color == COL_FFH ? -1 : effort; // fractional chroma has to settle first
    for(int c = 0; c < P.nc; c++)
      if(!ycc || !c) {
        int a = solve(c, e0);
        log("plane %d blocks unsolved: %d of %d\n", c, a, P.bw(c) * P.bh(c));
        for(int r = 0; r < 3 && a && requant(c, c); r++) {
          a = solve(c, e0);
          log("plane %d blocks unsolved: %d\n", c, a);
        }
      }
    refine(effort, 1);
  }

  // alternate between chroma and luma, working on the blocks around wrong pixels only
  void refine(int eff, int passes) {
    Plane *U = g_work.U;
    BlockSet *fl = g_wrong;
    Coefs *best = g_best;
    size_t bb = ~size_t(0), last = bb;
    const bool ycc = P.color >= COL_YCC6;
    for(int it = 0;; it++) {
      planes(U);
      bad = compare(U, fl);
      log("pass %d: %zu of %zu samples differ\n", it, bad, size_t(W0) * H0 * nc);
      if(bad < bb) {
        bb = bad;
        for(int c = 0; c < P.nc; c++)
          best[c].copy(K[c]);
      }
      if(!bad || it >= passes || (it && bad > last - last / 8))
        break;
      last = bad;
      const int ef = size_t(unsolved[0]) * 4 > size_t(P.bw(0)) * P.bh(0) ? 0 : eff; // hopeless cases don't get more time
      if(!ycc) {
        if(!ef)
          break;
        for(int c = 0; c < P.nc; c++)
          solve(c, ef, &fl[c]);
        continue;
      }
      chroma_obs(U);
      for(int c = 1; c < 3; c++)
        solve_chroma(c, ef, &fl[c], U[c]);
      luma_obs(U);
      solve(0, ef, &fl[0]);
    }
    if(bad != bb) {
      for(int c = 0; c < P.nc; c++)
        K[c].swap(best[c]);
      planes(U);
      bad = compare(U, nullptr);
    }
  }

  // ---- top level ------------------------------------------------------------------------------------------------

  // colour models worth a try, best first; leaves the last one tried active
  List<int, 8> colours() {
    List<int, 8> R;
    P.nc = nc;
    P.hs = P.vs = 1;
    P.ups = UPS_REPL;
    P.W = W0;
    P.H = H0;
    if(nc == 1) {
      R.add(COL_GRAY);
      return R;
    }
    double bm = 0;
    size_t bn = 0;
    int bc = COL_YCC6;
    double rate[COL_N] = {};
    static const int integer[] = {COL_YCC6, COL_YCC9, COL_STB, COL_FFS, COL_FFF, COL_FFC};
    for(int c : integer) {
      size_t n;
      double m = member_rate(c, n);
      log("colour %s: %.4f of unclipped pixels have an exact preimage\n", col_name[c], m);
      rate[c] = m;
      if(n > bn)
        bn = n, bm = m, bc = c;
    }
    similar.n = 0;
    for(int c = COL_YCC6; c < COL_N; c++)
      if(c != bc && rate[c] > bm - 0.01 && bm > 0.75)
        similar.add(c);
    if(bm > 0.35)
      R.add(bc);
    if(bm > 0.75)
      return R;
    R.add(COL_THOR);
    R.add(COL_FFX);
    R.add(COL_RGB);
    if(!(W0 & 1))
      R.add(COL_FFH);
    double e[8];
    for(int i = 0; i < R.n; i++) {
      const int c = R[i];
      P.color = c;
      make_full();
      int gx, gy;
      find_grid(F[0], gx, gy);
      const double v = lattice(F[0], get_geom(8, 8), sigma_of(0), gx, gy);
      log("colour %s: luma evidence %.3f\n", col_name[c], v);
      // in front of the first one which is clearly worse
      int j = 0;
      while(j < i && !(v > e[j] * 1.05))
        j++;
      for(int k = i; k > j; k--)
        e[k] = e[k - 1], R[k] = R[k - 1];
      e[j] = v;
      R[j] = c;
    }
    return R;
  }
  void set_colour(int c, bool grid) {
    ox = oy = 0;
    P.nc = nc;
    P.hs = P.vs = 1;
    P.ups = UPS_REPL;
    P.W = W0;
    P.H = H0;
    P.color = c;
    make_full();
    if(!grid)
      return;
    int gx, gy;
    find_grid(F[0], gx, gy);
    ox = (8 - gx) & 7;
    oy = (8 - gy) & 7;
    P.W = ox + W0;
    P.H = oy + H0;
    if(ox | oy)
      make_full();
  }
  // everything else, with colour, position and chroma layout given
  void solve_layout(int color, int x, int y, int hs, int vs, int ups) {
    P.nc = nc;
    P.color = color;
    P.hs = hs;
    P.vs = vs;
    P.ups = ups;
    ox = x;
    oy = y;
    P.W = ox + W0;
    P.H = oy + H0;
    for(Coefs &k : K)
      k.clear();
    make_full();
    find_quant();
    P.idct = color_idct(P.color) >= 0 ? color_idct(P.color) : want_idct >= 0 ? want_idct : hint_idct >= 0 ? hint_idct : P.color >= COL_FFS ? IDCT_FF : fast ? IDCT_FAST : IDCT_SLOW;
    auto flavour = [&]() { // the right tables need about the right flavour too
      if(want_idct >= 0 || color_idct(P.color) >= 0)
        return;
      double be = -1;
      int b = P.idct;
      const int ids[] = {P.idct, IDCT_SLOW, IDCT_FLTC, IDCT_THOR, IDCT_STB, IDCT_FAST, IDCT_FAST9, IDCT_FLT6, IDCT_FF};
      for(int id : ids) {
        if(id == IDCT_THOR && P.color > COL_RGB)
          continue;
        P.idct = id;
        double e = solvable(0, 64);
        if(e > be)
          be = e, b = id;
        if(be > 0.6)
          break;
      }
      P.idct = b;
    };
    try_tables(0);
    flavour();
    check_quant(0, 1);
    find_idct();
    if(P.color >= COL_YCC6)
      try_tables(1);
    check_quant(1, 2);
    solve_all();
  }
};
