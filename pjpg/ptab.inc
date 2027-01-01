// The trained start (prior.inc) as pjpg p learns it (ptrain.inc): each of
// its tables, the values a round's models start with, and what the rows of
// their mixers and SSEs and the fits' weights had become as each of them
// ended.
//
// A table is sections of rows (a mixer's, an SSE's points, the covariances
// of a family's decision slots) of n values each. A model state that takes
// it tells its sections and the values it starts with (begin(): all of a
// round's start with the same) and, as it ends, the values then of the rows
// that it moved (row()), each with a weight: how much the row learnt, or
// (a mixer's, version 155) each of its values did. After the round (next())
// a value is the weighted mean over the states that moved it; one that none
// moved stays. Where a table has no start yet (the plain one's), a row that
// no round has moved takes, in the upper half of a mixer whose first field
// is tm (a plane that takes a kept part's blocks), its counterpart's of the
// lower half, else the mean of the rows of its decision that some round
// moved; a point's and a covariance's row stay plain.

namespace pjpg_fw {

// rows of n values each; per: a row's decision is its number mod per (0:
// such a row stays as it started); tm: whether the halves are by it
struct PriorSec {
  sz rows;
  int n, per;
  bool tm;
};
// a table's values (none: null)
template <class T>
struct PriorRef {
  const T* p;
  sz n;
};
template <class T, sz N>
constexpr PriorRef<T> prior_ref(const T (&p)[N]) {
  return {p, N};
}
constexpr PriorRef<i32> prior_ref(decltype(nullptr)) { return {nullptr, 0}; }

// --- the SSEs' start (ja_FAM; archive version 154: sparse): of the points of
// a family's three in order, those that some image moved. u16 values: the
// points' number (two, the low 16 bits first), then by groups of 16 that
// have any: how many groups on from the last, which of the 16 (bits; none:
// only on), and a point's two each (ks_start()).
// f(point, its two values) of each in order
template <class F>
static void points_each(PriorRef<u16> r, const F& f) {
  sz g = 0;
  for (sz i = 2; i + 1 < r.n;) {
    g += (sz)r.p[i];
    const u32 m = (u32)r.p[i + 1];
    i += 2;
    for (u32 b = m; b; b &= b - 1, i += 2) f(g * 16 + (sz)__builtin_ctz(b), r.p + i);
  }
}
static sz points_n(PriorRef<u16> r) { return r.n < 2 ? 0 : (sz)r.p[0] | (sz)r.p[1] << 16; }
// its stream, of every point's two values (v, n points)
static void points_put(Buf<u16>& o, const i32* v, sz n) {
  o.push_back((u16)n), o.push_back((u16)(n >> 16));
  sz g = 0;
  for (sz i = 0; i * 16 < n; i++) {
    u16 m = 0;
    for (sz j = i * 16; j < n && j < i * 16 + 16; j++)
      if (v[2 * j] != ks_plain_t((int)(j % KS_N)) || v[2 * j + 1] != ks_plain_v) m |= (u16)(1 << (j & 15));
    if (!m) continue;
    for (; i - g > 65535; g += 65535) o.push_back(65535), o.push_back(0);
    o.push_back((u16)(i - g)), o.push_back(m);
    for (u32 b = m; b; b &= b - 1)
      for (int k = 0; k < 2; k++) o.push_back((u16)v[2 * (i * 16 + (sz)__builtin_ctz(b)) + k]);
    g = i;
  }
}

struct PriorTab {
  char name[12];    // (prior.inc's)
  bool u;           // (the SSEs' points: sparse, u16, there)
  int sh;           // (the values told have sh bits more than the table's)
  u32 keep;         // a row's start counts as a state of this weight in its mean
  bool on;          // cur is a start (else none: the plain one)
  bool fix;         // it is none, and stays so (prior.inc's nullptr)
  Buf<i32> cur;     // the start of this round's models
  Buf<i32> was;     // and as the first of them took it (the values that prime() sets otherwise are its own)
  Buf<i64> sum;     // the moved rows' values times their weights, summed, and the weights, a value each
  Buf<i64> cnt;
  Buf<u8> known;    // the rows that some round moved, or that were in cur at first
  Buf<PriorSec> sec;
  void Init(const char* nm, bool points, int bits, u32 kp) {
    memset((void*)this, 0, sizeof *this);
    snprintf(name, sizeof name, "%s", nm), u = points, sh = bits, keep = kp;
  }
  void Quit() { cur.Quit(), was.Quit(), sum.Quit(), cnt.Quit(), known.Quit(), sec.Quit(); }
  template <class T>
  void from(PriorRef<T> r) {
    on = r.p != nullptr, cur.reserve(r.n);
    for (sz i = 0; i < r.n; i++) cur.push_back(r.p[i]);
  }
  void from(PriorRef<u16> r) {  // (the points, each)
    on = true;
    for (sz i = 0, n = points_n(r); i < n; i++) cur.push_back(ks_plain_t((int)(i % KS_N))), cur.push_back(ks_plain_v);
    points_each(r, [&](sz i, const u16* v) {
      if (i < cur.size() / 2) cur[2 * i] = v[0], cur[2 * i + 1] = v[1];
    });
  }
  PriorRef<i32> ref() const { return {on ? cur.p : nullptr, on ? cur.size() : 0}; }

  // (under PriorTrain::g) the ns sections at s and their values, w[i] those
  // of the i-th, as they are told
  template <class T>
  void begin(const PriorSec* s, const T* const* w, sz ns) {
    if (fix || was.size()) return;
    sz n = 0, r = 0;
    for (sz i = 0; i < ns; i++) n += s[i].rows * (sz)s[i].n, r += s[i].rows;
    if (sec.empty()) sec.append(s, ns), sum.fill(n, 0), cnt.fill(n, 0), known.fill(r, on);
    was.reserve(n);
    for (sz i = 0; i < ns; i++)
      for (sz k = 0; k < s[i].rows * (sz)s[i].n; k++) was.push_back((i32)mean(w[i][k], 1));
  }
  // row k of section i as a state leaves it, its values v and its weight wt
  // (0: it moved none), or each value's own, wj
  template <class T>
  void row(sz i, sz k, const T* v, u32 wt, const u32* wj = nullptr) {
    if (fix || !was.size() || !wt) return;
    sz o = 0;
    for (sz j = 0; j < i; j++) o += sec[j].rows * (sz)sec[j].n;
    const sz n = (sz)sec[i].n;
    i64 *const to = sum.p + o + k * n, *const c = cnt.p + o + k * n;
    for (sz j = 0; j < n; j++) {
      const u32 w = wj ? wj[j] : wt;
      to[j] += (i64)v[j] * w, c[j] += w;
    }
  }
  // the first row of section i that counts where the rows of planes that take
  // kept parts alone do (kept): the upper halves by tm
  sz first(sz i, bool kept) const { return !kept ? 0 : sec[i].tm ? sec[i].rows / 2 : sec[i].rows; }
  // every row that moved, alike (the fits)
  template <class T>
  void add(const T* const* w, bool kept) {
    if (fix || !was.size()) return;
    for (sz i = 0, o = 0; i < sec.size(); o += sec[i].rows * (sz)sec[i].n, i++) {
      const sz n = (sz)sec[i].n;
      for (sz k = first(i, kept); k < sec[i].rows; k++) {
        bool mv = false;
        for (sz j = 0; j < n; j++) mv |= mean(w[i][k * n + j], 1) != was[o + k * n + j];
        row(i, k, w[i] + k * n, mv);
      }
    }
  }
  static i64 fdiv(i64 a, i64 b) { return a / b - (a % b < 0); }
  // (a / c in the table's unit, to the nearest)
  i64 mean(i64 a, i64 c) const {
    c *= (i64)1 << sh;
    return fdiv(a + c / 2, c);
  }
  // A covariance c (its lower half by rows, n values) kept to variances of
  // cap: a row and its column scaled as its variance is, so that it stays
  // one. (Some weights' inputs hardly tell them apart: what a round's rows
  // moved by widened their start, which the next round's then moved further
  // on, until at the fifth ac's first slot had left what 16 bits hold.)
  static void bound(i32* c, sz n, i32 cap) {
    u32 g[32];  // (Q15)
    for (sz i = 0, o = 0; o < n; o += ++i) {
      const i32 v = c[o + i];
      u32 r = 32768;
      if (v > cap) {
        const u64 t = ((u64)cap << 30) / (u32)v;
        r = 0;
        for (u32 b = 16384; b; b >>= 1)
          if ((u64)(r + b) * (r + b) <= t) r += b;
      }
      g[i] = r;
      for (sz j = 0; j <= i; j++) c[o + j] = (i32)((i64)c[o + j] * g[i] * g[j] >> 30);
    }
  }
  // the round done: the start of the next one's (cov: a family's
  // covariances, whose variances may be half of what a row's 16 bits hold)
  void next(bool cov = false) {
    if (!was.size()) return;  // (no model took it: ls's without a lossless image)
    if (!on) cur.swap(was);
    sz o = 0, r = 0;
    Buf<i64> a, c;  // (each decision's rows known: their values summed, their number)
    a.Init(), c.Init();
    for (const PriorSec& s : sec) {
      const sz n = (sz)s.n, h = s.rows / 2, per = (sz)s.per;
      for (sz k = 0; k < s.rows; k++) {
        for (sz j = o + k * n; j < o + k * n + n; j++) {
          if (!cnt[j]) continue;
          cur[j] = (i32)mean(sum[j] + (i64)cur[j] * keep * ((i64)1 << sh), cnt[j] + keep);
          known[r + k] = 1, on = true;
        }
      }
      a.clear(), c.clear(), a.fill(per * n, 0), c.fill(per, 0);
      for (sz k = 0; per && k < s.rows; k++) {
        if (!known[r + k]) continue;
        c[k % per]++;
        for (sz j = 0; j < n; j++) a[k % per * n + j] += cur[o + k * n + j];
      }
      for (sz k = 0; per && k < s.rows; k++) {
        if (known[r + k]) continue;
        i32* const to = cur.p + o + k * n;
        if (s.tm && k >= h) memcpy(to, to - h * n, n * sizeof(i32));
        else if (c[k % per])
          for (sz j = 0; j < n; j++) to[j] = (i32)fdiv(a[k % per * n + j], c[k % per]);
      }
      for (sz k = 0; cov && k < s.rows; k++) bound(cur.p + o + k * n, n, 1 << (KM_SQ + 14 - (r ? KM_Q2 : KM_Q1)));
      o += s.rows * n, r += s.rows;
    }
    a.Quit(), c.Quit();
    memset(sum.p, 0, sum.size() * sizeof *sum.p), memset(cnt.p, 0, cnt.size() * sizeof *cnt.p);
    was.clear();
  }
};

// --- the counters' start (jk_FAM, archive version 153): of a family's
// counters, its tables' in order and in each where its context hashed to all
// of the table's bits puts them, those that a start is known of. u16 values:
// the counters' number / 16 (two, the low 16 bits first), then by groups of
// 16 that have any: how many groups on from the last, which of the 16 (bits;
// none: only on), and a counter each, its P in 12 bits over the code of its
// count (kCellN).
static constexpr u16 kCellN[16] = {1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128, 192, 256};
// f(counter, P Q16, count) of each in order; cells: the family's counters
template <class U, class F>
static void cells_each(PriorRef<U> r, sz cells, const char* name, const F& f) {
  if (!r.p) return;
  if (r.n < 2 || ((sz)r.p[0] | (sz)r.p[1] << 16) != cells / 16) err_raise("internal: %s's counters' start in prior.inc is not its tables'", name);
  sz g = 0;
  for (sz i = 2; i + 1 < r.n;) {
    g += (sz)r.p[i];
    const u32 m = (u32)r.p[i + 1];
    i += 2;
    for (u32 b = m; b; b &= b - 1) {
      const u32 v = (u32)r.p[i++];
      f(g * 16 + (sz)__builtin_ctz(b), (v >> 4) * 16 + 8, (u32)kCellN[v & 15]);
    }
  }
}
// How pjpg p learns it: a pass whose models' counters start plain tells, of
// each counter that a model moved, its P as the model ends and the updates e
// behind it (told()). A counter's start is the models' mean, no model's weight
// over kCap, and as many updates as their disagreement allows: with S the
// weighted squares of their distances from the mean m, the share rho of
// m (1 - m) that is between models is what of S their own updates do not
// explain (the moments' estimate of a beta-binomial's), here drawn to
// 1 / (kN0 + 1) as by kPri models more; the count is twice the 1 / rho - 1 that
// it stands for (the updates to come are of one image, whose counters drift).
struct PriorCells {
  static constexpr i64 kCap = 64, kMin = 64, kPri = 2, kN0 = 16;
  struct Sum {
    u32 w, ww, e, n;  // the weights, their squares, the updates and the models
    u64 wp, wpp;      // the weights by P (Q16), by its square (Q24)
    u64 we, wwe;      // the weights and their squares by 1 / e (Q12)
  };
  char name[12];
  sz cells;  // (the family's counters; 0: it has no such start)
  Sum* s;    // the pass's
  Buf<u16> cur;
  bool on;
  // (r, prior.inc's start, is kept where it is of these tables, n counters,
  // and plain does not ask for none: whether it is of them)
  template <class T>
  bool Init(const char* nm, PriorRef<T> r, sz n, bool plain) {
    memset((void*)this, 0, sizeof *this);
    snprintf(name, sizeof name, "%s", nm), cells = n;
    const bool ok = !r.p || !n || (r.n >= 2 && ((sz)r.p[0] | (sz)r.p[1] << 16) == n / 16);
    on = r.p && ok && !plain;
    for (sz i = 0; on && i < r.n; i++) cur.push_back((u16)r.p[i]);
    return ok;
  }
  void drop() {
    if (s) tc_unmap(s, cells * sizeof(Sum)), s = nullptr;
  }
  void Quit() { drop(), cur.Quit(); }
  PriorRef<u16> ref() const { return {on ? cur.p : nullptr, on ? cur.size() : 0}; }
  // counter k as a model leaves it: P (Q16), e updates from 1/2 of the weight
  // w0 / 2 of one
  void told(sz k, u32 P, u32 e, int w0) {
    if (!e) return;
    if (!s) s = (Sum*)tc_map(cells * sizeof(Sum), "a family's counters' sums");
    const i64 q = ((i64)P * (2 * (i64)e + w0) - 32768 * (i64)w0) / (2 * (i64)e), p = q < 0 ? 0 : q > 65535 ? 65535 : q;
    const u32 w = e < kCap ? e : (u32)kCap;
    Sum& a = s[k];
    a.w += w, a.ww += w * w, a.e += e, a.n++;
    a.wp += (u64)(w * p), a.wpp += (u64)(w * (p * p >> 8));
    a.we += w * 4096 / e, a.wwe += w * w * 4096 / e;
  }
  // its code (start's u16)
  static u16 code(const Sum& a) {
    const i64 w = a.w, m = ((i64)a.wp + 16384) * 2 / (w * 2 + 1), v = m * (65536 - m) >> 8;  // (Q16, Q24)
    const i64 S = (i64)a.wpp - (m * (i64)a.wp >> 7) + ((m * m >> 8) * w);
    const i64 x = S <= 0 ? 0 : v > 0 ? S * 4096 / v : 0, A = (i64)a.we - (i64)a.wwe / w, B = w * 4096 - (i64)a.ww * 4096 / w;
    const i64 c = kPri * w * 4096 / a.n, hi = B - A + c, lo = x - A + c / (kN0 + 1);  // rho = lo / hi
    const i64 n = lo <= 0 ? 256 : hi <= lo ? 1 : 2 * (hi - lo) / lo;
    int j = 0;
    while (j < 15 && n * n > (i64)kCellN[j] * kCellN[j + 1]) j++;
    const i64 q = m >> 4;
    return (u16)((q < 0 ? 0 : q > 4095 ? 4095 : q) << 4 | j);
  }
  // the pass done: the start
  void next() {
    if (!cells || !s) return;
    cur.clear(), on = true;
    cur.push_back((u16)(cells / 16)), cur.push_back((u16)(cells / 16 >> 16));
    sz g = 0;
    for (sz i = 0; i < cells / 16; i++) {
      u16 v[16], m = 0;
      int n = 0;
      for (int j = 0; j < 16; j++)
        if (s[i * 16 + j].e >= kMin) m |= (u16)(1 << j), v[n++] = code(s[i * 16 + j]);
      if (!m) continue;
      for (; i - g > 65535; g += 65535) cur.push_back(65535), cur.push_back(0);
      cur.push_back((u16)(i - g)), cur.push_back(m), cur.append(v, n);
      g = i;
    }
    drop();
  }
};

// The tables, by family (Model's kFam_ numbers): the mixers' weights
// (jp_FAM), their covariances (jc_FAM), the SSEs' points (ja_FAM), the fits'
// (jp_fits), and the counters' (jk_FAM)
struct PriorTrain {
  static constexpr int N = 16;
  Gate g;
  bool learn;  // the round's models tell what they learnt
  bool cells;  // (and only their counters, which start plain)
  bool kept;   // (their rows of planes that take kept parts alone)
  PriorTab jp[N], jc[N], ja[N], fits;
  PriorCells jk[N];
};
// pjpg p's, which the compressor's models then start from in place of
// prior.inc's (null: not that run)
static PriorTrain* prior_train;

// (pjpg p) the ns sections of a family's mixers told to the tables of its
// weights m and covariances c: section i's rows of N inputs, w (Q24) and P,
// the decision slot of row k slot(i, k), its start's diagonal at dg + slot
// N; cs: c's section, the rows of a slot's covariance
template <int N, int PQ, class F>
static void prior_rows(PriorTab* m, PriorTab* c, sz i, const i32* w, const i16* P, const i32* dg, sz cs, const F& slot) {
  if (m->fix || !m->was.size()) return;
  const sz k0 = m->first(i, prior_train->kept), n = m->sec[i].rows;
  sz o = 0;
  for (sz j = 0; j < i; j++) o += m->sec[j].rows * (sz)m->sec[j].n;
  i64 q[km_half(N)];
  for (sz k = k0; k < n; k++) {
    const i16* const pk = P + k * N * N;
    const i32* const wk = w + k * N;
    if (!pk[0]) continue;
    const u32 wt = km_seen<N>(pk, dg + slot(k) * N);
    i32 a[N];
    for (int j = 0; j < N; j++) a[j] = m->was[o + k * N + (sz)j] * (1 << m->sh);
    u32 wj[N];  // (how much of its own variance is gone: none where the image lacks its input)
    for (int j = 0; j < N; j++) wj[j] = km_gone(pk[km_at<N>(j, j)], dg[slot(k) * N + (sz)j]);
    m->row(i, k, wk, wt, wj);
    km_moment<N, PQ>(q, pk, wk, a);
    c->row(cs, slot(k), q, wt);
  }
}
// (pjpg p) the covariances' starts of n decision slots told to table c as a
// model starts: the plain ones, by their diagonals dg and dgf (N and 8 a
// slot), which c takes where it has no start yet
template <int N>
static void prior_cov(PriorTab* c, int n, const i32* dg, const i32* dgf) {
  const PriorSec s[2] = {{(sz)n, (int)km_half(N), 0, false}, {(sz)n, (int)km_half(8), 0, false}};
  Buf<i32> a, b;
  a.Init(), b.Init();
  for (int k = 0; k < n; k++) {
    for (int i = 0; i < N; i++)
      for (int j = 0; j <= i; j++) a.push_back(j < i ? 0 : dg[k * N + i] << (26 - KM_Q1));
    for (int i = 0; i < 8; i++)
      for (int j = 0; j <= i; j++) b.push_back(j < i ? 0 : dgf[k * 8 + i] << (26 - KM_Q2));
  }
  const i32* const w[2] = {a.p, b.p};
  c->begin(s, w, 2);
  a.Quit(), b.Quit();
}
// (pjpg p) the points of a family's n SSEs told to table t: as a model
// starts, and (end) as it ends, those that moved, by what is gone of their
// start variances
static void prior_points(PriorTab* t, const ks_pt* const* a, const sz* m, int n, bool end) {
  auto var = [](i64 v) { return (i32)(v < 16 << 8 ? 16 << 8 : v > 65535 << 8 ? 65535 << 8 : v); };
  auto tell = [&](const ks_pt& p, int j, i32* v) {  // (8 bits below the table's units)
    const i32 z = p.t + ks_ident(j) + (32768 << (20 - KS_TQ));
    v[0] = z < 0 ? 0 : z > 65535 << 8 ? 65535 << 8 : z, v[1] = var((p.v + KS_V0) >> 4);
  };
  if (!end) {
    PriorSec s[4];
    Buf<i32> b[4];
    const i32* w[4];
    for (int i = 0; i < n; i++) {
      s[i] = {m[i], 2, 0, false}, b[i].Init();
      for (sz k = 0; k < m[i]; k++) {
        i32 v[2];
        tell(a[i][k], (int)(k % KS_N), v), b[i].append(v, 2);
      }
      w[i] = b[i].p;
    }
    t->begin(s, w, (sz)n);
    for (int i = 0; i < n; i++) b[i].Quit();
    return;
  }
  if (t->fix || !t->was.size()) return;
  const i32* was = t->was.p;
  for (int i = 0; i < n; was += 2 * m[i++])
    for (sz k = t->first((sz)i, prior_train->kept); k < m[i]; k++) {
      const i32* const p = was + 2 * k;
      i32 v[2];
      tell(a[i][k], (int)(k % KS_N), v);
      // (its variance about its start: its own and what it moved by)
      const i64 v0 = (i64)p[1] << 8, d = (v[0] - (p[0] << 8)) >> 4, wt = 1024 - ((i64)v[1] << 10) / v0;
      const i32 q[2] = {v[0], var(v[1] + (d * d >> 4))};
      if (wt > 0) t->row((sz)i, k, q, (u32)wt);
    }
}
}  // namespace pjpg_fw
