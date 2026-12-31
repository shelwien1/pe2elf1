// The trained start (prior.inc) as pjpg p learns it (ptrain.inc): each of
// its tables, the values a round's models start with, and what the rows of
// their mixers and SSEs and the fits' weights had become as each of them
// ended.
//
// A table is sections of rows (a mixer's, an SSE's points, the covariances
// of a family's decision slots) of n values each. A model state that takes
// it tells its sections and the values it starts with (begin(): all of a
// round's start with the same) and, as it ends, the values then of the rows
// that it moved (row()), each with a weight: how much the row learnt. After
// the round (next()) a row is the weighted mean over the states that moved
// it; one that none moved stays. Where a table has no start yet (the plain
// one's), a row that no round has moved takes, in the upper half of a mixer
// whose first field is tm (a plane that takes a kept part's blocks), its
// counterpart's of the lower half, else the mean of the rows of its decision
// that some round moved; a point's and a covariance's row stay plain.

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

struct PriorTab {
  char name[12];    // (prior.inc's)
  bool u;           // (its values u16, not i32)
  int sh;           // (the values told have sh bits more than the table's)
  u32 keep;         // a row's start counts as a state of this weight in its mean
  bool on;          // cur is a start (else none: the plain one)
  bool fix;         // it is none, and stays so (prior.inc's nullptr)
  Buf<i32> cur;     // the start of this round's models
  Buf<i32> was;     // and as the first of them took it (the values that prime() sets otherwise are its own)
  Buf<i64> sum;     // the moved rows' values times their weights, summed, and the weights
  Buf<i64> cnt;
  Buf<u8> known;    // the rows that some round moved, or that were in cur at first
  Buf<PriorSec> sec;
  void Init(const char* nm, bool u16s, int bits, u32 kp) {
    memset((void*)this, 0, sizeof *this);
    snprintf(name, sizeof name, "%s", nm), u = u16s, sh = bits, keep = kp;
  }
  void Quit() { cur.Quit(), was.Quit(), sum.Quit(), cnt.Quit(), known.Quit(), sec.Quit(); }
  template <class T>
  void from(PriorRef<T> r) {
    on = r.p != nullptr, cur.reserve(r.n);
    for (sz i = 0; i < r.n; i++) cur.push_back(r.p[i]);
  }
  PriorRef<i32> ref() const { return {on ? cur.p : nullptr, on ? cur.size() : 0}; }

  // (under PriorTrain::g) the ns sections at s and their values, w[i] those
  // of the i-th, as they are told
  template <class T>
  void begin(const PriorSec* s, const T* const* w, sz ns) {
    if (fix || was.size()) return;
    sz n = 0, r = 0;
    for (sz i = 0; i < ns; i++) n += s[i].rows * (sz)s[i].n, r += s[i].rows;
    if (sec.empty()) sec.append(s, ns), sum.fill(n, 0), cnt.fill(r, 0), known.fill(r, on);
    was.reserve(n);
    for (sz i = 0; i < ns; i++)
      for (sz k = 0; k < s[i].rows * (sz)s[i].n; k++) was.push_back((i32)mean(w[i][k], 1));
  }
  // row k of section i as a state leaves it, its values v and its weight wt
  // (0: it moved none)
  template <class T>
  void row(sz i, sz k, const T* v, u32 wt) {
    if (fix || !was.size() || !wt) return;
    sz o = 0, r = 0;
    for (sz j = 0; j < i; j++) o += sec[j].rows * (sz)sec[j].n, r += sec[j].rows;
    const sz n = (sz)sec[i].n;
    i64* const to = sum.p + o + k * n;
    for (sz j = 0; j < n; j++) to[j] += (i64)v[j] * wt;
    cnt[r + k] += wt;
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
        if (!cnt[r + k]) continue;
        for (sz j = 0; j < n; j++) {
          i32& v = cur[o + k * n + j];
          v = (i32)mean(sum[o + k * n + j] + (i64)v * keep * ((i64)1 << sh), cnt[r + k] + keep);
        }
        known[r + k] = 1, on = true;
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

// The tables, by family (Model's kFam_ numbers): the mixers' weights
// (jp_FAM), their covariances (jc_FAM), the SSEs' points (ja_FAM), and the
// fits' (jp_fits)
struct PriorTrain {
  static constexpr int N = 16;
  Gate g;
  bool learn;  // the round's models tell what they learnt
  bool kept;   // (their rows of planes that take kept parts alone)
  PriorTab jp[N], jc[N], ja[N], fits;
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
    m->row(i, k, wk, wt);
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
