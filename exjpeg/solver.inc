// exjpeg - per-block lattice search: find quantized coefficients whose decoded samples
// fall into given per-sample intervals. Exact samples give intervals of width 1, clipped
// samples one-sided intervals, samples outside of the image no constraint at all.

static const float INF = INFINITY;

// Basis functions of a (8|16)x(8|16) IDCT fed with 8x8 coefficients, in sample units
struct Geom {
  int w, h, n;
  float nrm;                      // nrm = squared norm of every basis function
  alignas(32) float bb[64 * 256]; // basis images, n samples each
  const float *B(int k) const { return bb + k * n; }
  float bx[8][16], by[8][16];
  Geom(int W, int H) : w(W), h(H), n(W * H), nrm(float(W * H) / 64) {
    for(int u = 0; u < 8; u++) {
      for(int x = 0; x < w; x++)
        bx[u][x] = w == 16 ? dct_f16[u][x] : dct_f8[u][x];
      for(int y = 0; y < h; y++)
        by[u][y] = h == 16 ? dct_f16[u][y] : dct_f8[u][y];
    }
    for(int v = 0; v < 8; v++)
      for(int u = 0; u < 8; u++)
        for(int y = 0; y < h; y++)
          for(int x = 0; x < w; x++)
            bb[(v * 8 + u) * n + y * w + x] = by[v][y] * bx[u][x];
  }
  // forward transform; s is level-shifted
  void fdct(const float *s, float *D) const {
    float t[8 * 16];
    for(int y = 0; y < h; y++)
      for(int u = 0; u < 8; u++) {
        float a = 0;
        for(int x = 0; x < w; x++)
          a += s[y * w + x] * bx[u][x];
        t[y * 8 + u] = a;
      }
    float k = 1 / nrm;
    for(int v = 0; v < 8; v++) {
      float a[8] = {};
      for(int y = 0; y < h; y++)
        for(int u = 0; u < 8; u++)
          a[u] += t[y * 8 + u] * by[v][y];
      for(int u = 0; u < 8; u++)
        D[v * 8 + u] = a[u] * k;
    }
  }
};
static const Geom geoms[4] = {Geom(8, 8), Geom(16, 8), Geom(8, 16), Geom(16, 16)};
inline const Geom &get_geom(int w, int h) { return geoms[(w == 16) + 2 * (h == 16)]; }

struct Obs {
  alignas(32) float lo[256], hi[256], t[256], wt[256];
  float piv = 0;
}; // interval, target, confidence (1=exact), inverse variance of guessed samples (wt=0)

struct Solver {
  const Geom &G;
  DQ D;
  float q[64];
  int n;
  float eps, half; // q = effective steps
  float pv[64];    // prior variance of dequantized coefficients
  bool noisy;      // inexact integer arithmetic
  bool frac;       // samples carry fractional bits
  Solver(const Geom &g, int idct, const u16 *Q) : G(g), n(g.n) {
    D.init(idct, Q);
    for(int k = 0; k < 64; k++)
      q[k] = eff_step(is_fast(idct), Q[k], k);
    frac = idct == IDCT_THOR;
    noisy = is_fast(idct);
    eps = half = frac ? 0.02f : 0.001f;
    for(float &p : pv)
      p = 2500;
  }
  void half_open() {
    if(frac)
      half = -0.02f;
  } // upper interval bounds are exclusive (1/16 steps, no colour conversion)

  // number of samples outside of their intervals under the exact decoder model
  int check(const Obs &o, const s16 *c) const {
    int z[256], e = 0;
    idct_block(D, c, z, G.w, G.h);
    float k = frac ? 1.0f / 16 : 1.0f;
    for(int i = 0; i < n; i++) {
      float v = float(z[i]) * k;
      e += v < o.lo[i] - eps || v > o.hi[i] + half;
    }
    return e;
  }
  // about the number of bits for the coefficients and the samples they get wrong
  int bits(const Obs &o, const s16 *c) const {
    int z[256], e = 0;
    idct_block(D, c, z, G.w, G.h);
    float k = frac ? 1.0f / 16 : 1.0f;
    for(int i = 0; i < n; i++) {
      float v = float(z[i]) * k, d = max(o.lo[i] - eps - v, v - o.hi[i] - half);
      if(d > 0)
        e += 4 + 2 * nbits(int(min(d, 255.f)) + 1);
    }
    for(int i = 0; i < 64; i++)
      if(c[i])
        e += 4 + nbits(c[i]);
    return e;
  }
  static s16 rq(float v, int k) { return s16(iclamp(int(lrintf(v)), k ? -1023 : -1024, 1023)); } // keeps DC differences within 11 bits, as baseline needs
  void round_all(const float *d, s16 *c) const {
    for(int k = 0; k < 64; k++)
      c[k] = rq(d[k] / q[k], k);
  }

  // direct rounding, with feedback of the model's deviation from an ideal IDCT and of soft samples
  int direct(const Obs &o, s16 *c, int iters = 6) const {
    float s[256], d[64], z[256];
    s16 p[64], b[64];
    int be = 1 << 30;
    for(int i = 0; i < n; i++)
      s[i] = o.t[i] - 128;
    G.fdct(s, d);
    round_all(d, c);
    for(int it = 0;; it++) {
      int e = check(o, c);
      if(e < be)
        be = e, memcpy(b, c, sizeof b);
      if(!e || it >= iters)
        break;
      idct_block(D, c, z, G.w, G.h);
      for(int i = 0; i < n; i++) {
        float t = o.wt[i] >= 1 ? o.t[i] : min(max(o.wt[i] > 0 && o.lo[i] == -INF && o.hi[i] == INF ? o.t[i] : z[i], o.lo[i]), o.hi[i]);
        s[i] = t - z[i];
      }
      G.fdct(s, d);
      for(int k = 0; k < 64; k++)
        d[k] += float(c[k]) * q[k];
      memcpy(p, c, sizeof p);
      round_all(d, c);
      if(!memcmp(p, c, sizeof p))
        break;
    }
    memcpy(c, b, sizeof b);
    return be;
  }

  typedef float V8 __attribute__((vector_size(32)));
  static V8 ld(const float *p) {
    V8 v;
    memcpy(&v, p, 32);
    return v;
  }
  static float hsum(V8 v) {
    float a[8];
    memcpy(a, &v, 32);
    return ((a[0] + a[4]) + (a[2] + a[6])) + ((a[1] + a[5]) + (a[3] + a[7]));
  }

  // sum of squared interval violations of r + a*B
  static float viol(const float *r, const float *b, float a, const float *lo, const float *hi, int n) {
    V8 s = {}, A = {a, a, a, a, a, a, a, a};
    const V8 z = {};
    for(int i = 0; i < n; i += 8) {
      V8 v = ld(r + i) + A * ld(b + i), x = ld(lo + i) - v, y = v - ld(hi + i);
      x = x > y ? x : y;
      x = x > z ? x : z;
      s += x * x;
    }
    return hsum(s);
  }

  // Tabu search over single +-1 steps, minimizing violation + lam * distance to the real-valued estimate.
  // Moves are ranked by the gradient of the violation, only the best few are evaluated exactly.
  int tabu(const Obs &o, s16 *c, int maxit, u32 seed) const {
    alignas(32) float r[256], lo[256], hi[256], x[256];
    float z[256], d[64], s[256], qn[64];
    bool full = true;
    // aiming a bit inside of the intervals makes the search converge a lot better
    for(int i = 0; i < n; i++) {
      float m = min(0.12f, 0.2f * (o.hi[i] - o.lo[i]));
      lo[i] = o.lo[i] + m;
      hi[i] = o.hi[i] - m;
      full &= o.wt[i] >= 1 && lo[i] > -INF && hi[i] < INF;
    }
    auto refresh = [&]() {
      idct_block(D, c, z, G.w, G.h);
      memcpy(r, z, n * sizeof(float));
    }; // real decoder at the current point
    refresh();
    // real-valued estimate; coefficients far from a rounding boundary never move in fully known blocks
    for(int i = 0; i < n; i++)
      s[i] = (o.wt[i] >= 1 ? o.t[i] : min(max(z[i], o.lo[i]), o.hi[i])) - z[i];
    G.fdct(s, d);
    for(int k = 0; k < 64; k++)
      d[k] = float(c[k]) + d[k] / q[k], qn[k] = q[k] * q[k] * G.nrm;
    struct Mv {
      int k;
      float a, l1, l0;
      int until;
    };
    Mv mv[128];
    int m = 0, rev[128]; // cost change of a move = a*(l1*c+l0)+const
    for(int k = 0; k < 64; k++)
      for(int sg = -1; sg <= 1; sg += 2) {
        if(q[k] > 1e5f)
          continue;
        if(full && qn[k] * (1 - 2 * fabsf(d[k] - c[k])) > 1.2f)
          continue;
        mv[m++] = {k, float(sg), 0, 0, 0};
      }
    if(!m)
      return check(o, c);
    for(int i = 0; i < m; i++) {
      rev[i] = i;
      for(int j = i - 1; j <= i + 1; j += 2)
        if(j >= 0 && j < m && mv[i].k == mv[j].k)
          rev[i] = j;
    }
    for(int i = 0; i < m; i++) {
      int k = mv[i].k;
      float e = full ? 0.03f * qn[k] : 0.0015f * qn[k], p = full ? 0 : 0.02f * q[k] * q[k] / pv[k];
      mv[i].l1 = 2 * (e + p);
      mv[i].l0 = -2 * e * d[k];
    }
    const int top = 5;
    const float slack = 0.12f + (frac ? 0.08f : noisy ? 0.25f : 0.06f);
    s16 b[64];
    memcpy(b, c, sizeof b);
    int be = check(o, c);
    float V = viol(r, r, 0, lo, hi, n), bV = V;
    int since = 0;
    for(int it = 1; it <= maxit && be; it++) {
      const V8 zz = {};
      V8 mx = {};
      for(int i = 0; i < n; i += 8) {
        V8 v = ld(r + i), p = v - ld(hi + i), q = ld(lo + i) - v;
        p = p > zz ? p : zz;
        q = q > zz ? q : zz;
        mx = mx > p ? mx : p;
        mx = mx > q ? mx : q;
        p -= q;
        memcpy(x + i, &p, 32);
      }
      {
        float a[8], h = 0;
        memcpy(a, &mx, 32);
        for(float v : a)
          h = max(h, v);
        if(h < slack || V <= bV * 1.05f) {
          int e = check(o, c);
          if(e < be) {
            be = e;
            memcpy(b, c, sizeof b);
            if(!be)
              break;
          }
        }
      }
      float sc[128];
      int id[128], na = 0, last = -1;
      float g = 0;
      for(int i = 0; i < m; i++) {
        int k = mv[i].k;
        if(mv[i].until > it)
          continue;
        if(k != last) {
          const float *B = G.B(k);
          V8 t = {};
          for(int j = 0; j < n; j += 8)
            t += ld(x + j) * ld(B + j);
          g = 2 * hsum(t) * q[k];
          last = k;
        }
        float a = mv[i].a;
        if(fabsf(c[k] + a) > 1023)
          continue;
        sc[na] = a * (g + mv[i].l1 * c[k] + mv[i].l0) + 0.5f * mv[i].l1 + 0.35f * qn[k];
        id[na++] = i;
      } // about 1/3 of the samples will be at their bounds
      if(!na)
        continue;
      float bv = 1e30f, bt = 0;
      int bi = -1;
      for(int e = 0; e < top && e < na; e++) {
        int w = e;
        for(int j = e + 1; j < na; j++)
          if(sc[j] < sc[w])
            w = j;
        swap(sc[e], sc[w]);
        swap(id[e], id[w]);
        const Mv &M = mv[id[e]];
        int k = M.k;
        float t = viol(r, G.B(k), M.a * q[k], lo, hi, n), v = t + M.a * (M.l1 * c[k] + M.l0) + 0.5f * M.l1;
        if(v < bv)
          bv = v, bt = t, bi = id[e];
      }
      int k = mv[bi].k;
      float a = mv[bi].a * q[k];
      c[k] = s16(c[k] + (mv[bi].a > 0 ? 1 : -1));
      V = bt;
      const float *B = G.B(k);
      for(int i = 0; i < n; i++)
        r[i] += a * B[i];
      seed = seed * 1103515245u + 12345u;
      mv[rev[bi]].until = it + 3 + int((seed >> 16) % 5);
      if(V < bV * 0.999f) {
        bV = V;
        since = 0;
      } else
        since++;
      if((it & 63) == 0)
        refresh();
      if(!full && since > maxit / 3)
        break;
    }
    memcpy(c, b, sizeof b);
    return be;
  }

  // enumerate roundings of a fully known block in order of increasing L2 distance
  int dfs(const Obs &o, s16 *c, long maxnodes) const {
    float z[256], s[256], d[64];
    s16 c0[64];
    memcpy(c0, c, sizeof c0);
    idct_block(D, c, z, G.w, G.h);
    for(int i = 0; i < n; i++)
      s[i] = o.t[i] - z[i];
    G.fdct(s, d);
    for(int k = 0; k < 64; k++) {
      d[k] += float(c[k]) * q[k];
    }
    s16 e[64];
    round_all(d, e);
    idct_block(D, e, z, G.w, G.h);
    struct It {
      float cost;
      int k;
      float a;
    };
    It it[64];
    for(int k = 0; k < 64; k++) {
      float f = d[k] / q[k] - e[k];
      it[k] = {float(q[k]) * q[k] * G.nrm * (1 - 2 * fabsf(f)), k, f > 0 ? float(q[k]) : -float(q[k])};
    }
    sort(it, 64, [](const It &a, const It &b) { return a.cost != b.cost ? a.cost < b.cost : a.k < b.k; });
    alignas(32) float lo[256], hi[256];
    for(int i = 0; i < n; i++)
      lo[i] = o.lo[i] - 0.004f, hi[i] = o.hi[i] + 0.004f;
    long cnt = 0;
    bool found = false;
    float blo = 0, bhi = 0;
    float st[66 * 256];
    memcpy(st, z, n * sizeof(float));
    auto rec = [&](auto &self, int p, float b, int lev) -> void {
      const float *r = st + n * lev;
      float *w = st + n * (lev + 1);
      for(; p < 64 && !found; p++) {
        float cc = b + it[p].cost;
        if(cc > bhi || cnt > maxnodes || lev >= 64)
          return;
        cnt++;
        int k = it[p].k;
        const float *B = G.B(k);
        int ds = it[p].a > 0 ? 1 : -1;
        for(int i = 0; i < n; i++)
          w[i] = r[i] + it[p].a * B[i];
        e[k] = s16(e[k] + ds);
        if(cc >= blo && viol(w, w, 0, lo, hi, n) < 0.02f && !check(o, e)) {
          found = true;
          return;
        }
        self(self, p + 1, cc, lev + 1);
        if(found)
          return;
        e[k] = s16(e[k] - ds);
      }
    };
    for(bhi = 0.4f; bhi < 6 && !found && cnt < maxnodes; blo = bhi, bhi += 0.3f)
      rec(rec, 0, 0, 0);
    if(found) {
      memcpy(c, e, sizeof e);
      return 0;
    }
    memcpy(c, c0, sizeof c0);
    return check(o, c);
  }

  // K-best successive lattice decoding with a Gaussian prior, for blocks with missing/clipped samples
  // free: coefficients with unknown quantizer, left real-valued and returned in mu
  enum { MAX_BEAM = 1024 }; // largest M
  int kbest(const Obs &o, s16 *c, int M, float pscale, const s16 *at = nullptr, const char *free = nullptr, float *mu = nullptr) const {
    // deviation of the real decoder from the linear model around "at" (rounding bias, inexact constants)
    float dev[256];
    {
      s16 z0[64] = {};
      if(!at)
        at = z0;
      idct_block(D, at, dev, G.w, G.h);
      for(int i = 0; i < n; i++)
        dev[i] -= 128;
      for(int k = 0; k < 64; k++)
        if(at[k]) {
          float a = float(at[k]) * q[k];
          for(int i = 0; i < n; i++)
            dev[i] -= a * G.B(k)[i];
        }
    }
    double A[64 * 64] = {}, b[64] = {};
    for(int i = 0; i < n; i++) {
      float w = o.wt[i];
      if(w <= 0 && !(o.piv > 0))
        continue;
      float wd = o.hi[i] - o.lo[i];
      double iv = w <= 0 ? double(o.piv) : w >= 1 ? 10.0 : wd < INF ? 1.0 / (wd * wd / 12 + 0.02) : 0.02 * w;
      float x[64];
      for(int k = 0; k < 64; k++)
        x[k] = G.B(k)[i];
      for(int k = 0; k < 64; k++) {
        double a = iv * x[k];
        b[k] += a * (o.t[i] - 128 - dev[i]);
        double *Ak = &A[k * 64];
        for(int j = 0; j <= k; j++)
          Ak[j] += a * x[j];
      }
    }
    for(int k = 0; k < 64; k++) {
      A[k * 65] += 1.0 / (k ? double(pv[k]) * pscale : 1e5);
      for(int j = 0; j < k; j++)
        A[j * 64 + k] = A[k * 64 + j];
    }
    // P = A^-1 (Gauss-Jordan on an SPD matrix)
    for(int k = 0; k < 64; k++) {
      double p = 1 / A[k * 65];
      A[k * 65] = 1;
      for(int j = 0; j < 64; j++)
        A[k * 64 + j] *= p;
      for(int i = 0; i < 64; i++)
        if(i != k) {
          double f = A[i * 64 + k];
          if(f == 0)
            continue;
          A[i * 64 + k] = 0;
          for(int j = 0; j < 64; j++)
            A[i * 64 + j] -= f * A[k * 64 + j];
        }
    }
    float P[64 * 64];
    for(int i = 0; i < 64 * 64; i++)
      P[i] = float(A[i]);
    struct Beam {
      float cost;
      float mu[64];
      s16 c[64];
    };
    Beam beams[2][MAX_BEAM], *B = beams[0], *N = beams[1];
    int nb = 1;
    B[0].cost = 0;
    memset(B[0].c, 0, sizeof B[0].c);
    for(int k = 0; k < 64; k++) {
      double m = 0;
      for(int j = 0; j < 64; j++)
        m += A[k * 64 + j] * b[j];
      B[0].mu[k] = float(m);
    }
    bool done[64] = {};
    int steps = 64;
    if(free)
      for(int k = 0; k < 64; k++)
        if(free[k])
          done[k] = true, steps--;
    struct Cand {
      float cost;
      int b;
      s16 v;
    };
    List<Cand, 3 * MAX_BEAM> cd;
    for(int step = 0; step < steps; step++) {
      int k = -1;
      float bp = 1e30f;
      for(int j = 0; j < 64; j++)
        if(!done[j]) {
          float r = P[j * 65] / (float(q[j]) * q[j]);
          if(r < bp)
            bp = r, k = j;
        }
      done[k] = true;
      float pk = max(P[k * 65], 1e-7f), qk = q[k];
      cd.n = 0;
      for(int i = 0; i < nb; i++) {
        float x = B[i].mu[k] / qk;
        int r0 = rq(x, k), r1 = x > r0 ? r0 + 1 : r0 - 1;
        const int rs[3] = {r0, r1, 2 * r0 - r1};
        for(int r : rs) {
          float e = (x - r) * qk;
          cd.add({B[i].cost + e * e / pk, i, s16(r)});
        }
      }
      int m = min(min(M, int(MAX_BEAM)), cd.n);
      sort_best(cd.a, cd.n, m, [](const Cand &a, const Cand &b) { return a.cost != b.cost ? a.cost < b.cost : a.b != b.b ? a.b < b.b : a.v < b.v; });
      while(m > 1 && cd[m - 1].cost > cd[0].cost + 40)
        m--;
      float g[64];
      for(int j = 0; j < 64; j++)
        g[j] = done[j] && j != k && !(free && free[j]) ? 0 : P[j * 64 + k] / pk;
      for(int i = 0; i < m; i++) {
        N[i] = B[cd[i].b];
        N[i].cost = cd[i].cost;
        N[i].c[k] = cd[i].v;
        float e = N[i].mu[k] - cd[i].v * qk;
        for(int j = 0; j < 64; j++)
          N[i].mu[j] -= g[j] * e;
      }
      for(int i = 0; i < 64; i++)
        if(!done[i] || (free && free[i])) {
          float f = P[i * 64 + k] / pk;
          if(f != 0)
            for(int j = 0; j < 64; j++)
              P[i * 64 + j] -= f * P[k * 64 + j];
        }
      swap(B, N);
      nb = m;
    }
    if(mu) {
      memcpy(mu, B[0].mu, sizeof B[0].mu);
      return 0;
    }
    int be = 1 << 30;
    s16 best[64];
    float bv = 1e30f;
    for(int i = 0; i < nb; i++) {
      const Beam &x = B[i];
      int e = check(o, x.c);
      float z[256];
      idct_block(D, x.c, z, G.w, G.h);
      float v = viol(z, z, 0, o.lo, o.hi, n);
      if(e < be || (e == be && v < bv))
        be = e, bv = v, memcpy(best, x.c, sizeof best);
      if(!e)
        break;
    }
    memcpy(c, best, sizeof best);
    return be;
  }

  // thorough search, c holds the best known solution on entry. effort -1..3
  int hard(const Obs &in, s16 *c, int effort) const {
    int be = check(in, c);
    if(!be)
      return 0;
    Obs o = in;
    int known = 0, one = 0;
    for(int i = 0; i < n; i++) {
      bool two = o.lo[i] > -INF && o.hi[i] < INF;
      known += two && o.wt[i] >= 1;
      one += !two && (o.lo[i] > -INF || o.hi[i] < INF);
    }
    s16 t[64], at[64];
    memcpy(t, c, sizeof t);
    auto take = [&](int e) {
      if(e < be) {
        be = e;
        memcpy(c, t, sizeof t);
      }
      return be == 0;
    };
    if(known == n) {
      if(take(dfs(o, t, effort < 0 ? 300 : effort < 1 ? 1000 : 3000)) || effort < 0)
        return be; // cheap if few steps are small
      for(int r = 0, it = 1500; r <= effort; r++, it *= 4) {
        memcpy(t, c, sizeof t);
        if(take(tabu(o, t, it, r * 7 + 1)))
          return 0;
      }
      if(effort > 0) {
        memcpy(t, c, sizeof t);
        take(dfs(o, t, effort > 1 ? 400000 : 60000));
      }
      return be;
    }
    for(int i = 0; i < n; i++)
      if(o.wt[i] < 1 && (o.lo[i] > -INF) != (o.hi[i] < INF)) {
        bool up = o.lo[i] > -INF;
        o.t[i] = up ? o.lo[i] + 3 : o.hi[i] - 3;
        o.wt[i] = 0.9f;
      }
    // samples outside of the image: encoders replicate the last row/column before the transform
    float piv = 0;
    int W = G.w, H = G.h;
    {
      bool any = false, left = false;
      for(int i = 0; i < n; i++)
        any |= o.wt[i] <= 0;
      if(any) {
        int x0 = W, x1 = -1, y0 = H, y1 = -1;
        for(int i = 0; i < n; i++)
          if(o.wt[i] > 0)
            x0 = min(x0, i % W), x1 = max(x1, i % W), y0 = min(y0, i / W), y1 = max(y1, i / W);
        if(x1 >= 0) {
          left = x0 > 0 || y0 > 0;
          for(int i = 0; i < n; i++)
            if(o.wt[i] <= 0) {
              int j = iclamp(i / W, y0, y1) * W + iclamp(i % W, x0, x1);
              o.t[i] = o.t[j];
            }
          float nv = 0;
          for(int k = 0; k < 64; k++)
            nv += min(q[k] * q[k] / 12, pv[k]) / 64;
          piv = 1 / (2 * nv + 0.5f + (left ? 200 : 0));
        }
      }
    }
    if(effort < 0) {
      take(kbest(o, t, 8, 1, t));
      return be;
    }
    for(int pass = 0; pass < 1 + effort; pass++)
      for(int pad = piv > 0; pad >= 0; pad--) {
        float ps = pass & 1 ? 12.f : 1.f;
        int M = (8 << effort) << (one ? pass : min(pass * 2, 4));
        o.piv = pad ? piv : 0;
        for(int r = 0; r < 3; r++) {
          memcpy(at, t, sizeof t);
          if(take(kbest(o, t, M, ps, at)))
            return 0;
          // one-sided constraints that got violated become (nearly) exact observations at their bound
          float z[256];
          idct_block(D, t, z, G.w, G.h);
          bool ch = false;
          for(int i = 0; i < n; i++)
            if(in.wt[i] < 1 && in.wt[i] > 0) {
              if(z[i] < in.lo[i] - eps) {
                o.t[i] = min(in.lo[i] + 0.4f, in.hi[i]);
                o.wt[i] = 1;
                ch = true;
              } else if(z[i] > in.hi[i] + eps) {
                o.t[i] = max(in.hi[i] - 0.4f, in.lo[i]);
                o.wt[i] = 1;
                ch = true;
              }
            }
          if(!ch)
            break;
        }
        memcpy(t, c, sizeof t);
        if(take(tabu(in, t, pass ? 600 : 200, pass + 1)))
          return 0;
        if(pad == 0 && pass < effort)
          for(int i = 0; i < n; i++)
            if(in.wt[i] < 1 && (in.lo[i] > -INF) != (in.hi[i] < INF)) {
              bool up = in.lo[i] > -INF;
              o.t[i] = up ? in.lo[i] + 1 + 2 * pass * 4 : in.hi[i] - 1 - 2 * pass * 4;
              o.wt[i] = 0.9f;
            }
      }
    return be;
  }
};
