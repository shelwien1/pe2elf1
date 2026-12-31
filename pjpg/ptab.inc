// The trained start (prior.inc) as pjpg p learns it (ptrain.inc): each of
// its tables, the values a round's models start with, and what the rows of
// their mixers and APMs and the fits' weights had become as each of them
// ended.
//
// A table is sections of rows, a mixer's or an APM's, of n values each. A
// model state that takes it tells its sections and the values it starts with
// (begin(): all of a round's start with the same) and, as it ends, its
// values then (add()), of which the rows that moved count. After the round
// (next()) a row is the mean over the states that moved it, and 3/4 of what
// the round before changed it by further (over the 186 images of version
// 151's training set from its start, 8 rounds so gain 0.119 %, without
// 0.092 %, 16 rounds without 0.110 %; 1/2 of it 0.108 %); one that none
// moved stays. Where a table has no start yet (the plain one's), a row that
// no round has moved takes, in the upper half of a mixer whose first field is
// tm (a plane that takes a kept part's blocks), its counterpart's of the
// lower half, else the mean of the rows of its decision that some round
// moved; an APM's row stays plain.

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
  int kind;         // a row's mean: 0 rounded down, 1 to the nearest (a half up), 2 to the nearest (a half to the even one)
  i32 lo, hi;       // (its values' bounds)
  bool on;          // cur is a start (else none: the plain one)
  bool fix;         // it is none, and stays so (prior.inc's nullptr)
  Buf<i32> cur;     // the start of this round's models
  Buf<i32> was;     // and as the first of them took it (the values that prime() sets otherwise are its own)
  Buf<i32> vel;     // what the round before changed each value by
  Buf<i64> sum;     // the moved rows' values, summed, and how many states moved each
  Buf<u32> cnt;
  Buf<u8> known;    // the rows that some round moved, or that were in cur at first
  Buf<PriorSec> sec;
  void Init(const char* nm, int k, i32 a, i32 b) {
    memset((void*)this, 0, sizeof *this);
    snprintf(name, sizeof name, "%s", nm), kind = k, lo = a, hi = b, u = k == 1;
  }
  void Quit() { cur.Quit(), was.Quit(), vel.Quit(), sum.Quit(), cnt.Quit(), known.Quit(), sec.Quit(); }
  template <class T>
  void from(PriorRef<T> r) {
    on = r.p != nullptr, cur.reserve(r.n);
    for (sz i = 0; i < r.n; i++) cur.push_back(r.p[i]);
  }
  PriorRef<i32> ref() const { return {on ? cur.p : nullptr, on ? cur.size() : 0}; }

  // (under PriorTrain::g) the ns sections at s and their values, w[i] those
  // of the i-th
  template <class T>
  void begin(const PriorSec* s, const T* const* w, sz ns) {
    if (fix || was.size()) return;
    sz n = 0, r = 0;
    for (sz i = 0; i < ns; i++) n += s[i].rows * (sz)s[i].n, r += s[i].rows;
    if (sec.empty()) sec.append(s, ns), sum.fill(n, 0), cnt.fill(r, 0), known.fill(r, on);
    was.reserve(n);
    for (sz i = 0; i < ns; i++)
      for (sz k = 0; k < s[i].rows * (sz)s[i].n; k++) was.push_back(w[i][k]);
  }
  // (kept: the rows of the upper halves by tm alone)
  template <class T>
  void add(const T* const* w, bool kept) {
    if (fix || !was.size()) return;
    sz o = 0, r = 0;
    for (sz i = 0; i < sec.size(); i++) {
      const sz n = (sz)sec[i].n, m = sec[i].rows, k0 = !kept ? 0 : sec[i].tm ? m / 2 : m;
      for (sz k = k0; k < m; k++) {
        const T* const q = w[i] + k * n;
        const i32* const p = was.p + o + k * n;
        bool mv = false;
        for (sz j = 0; j < n; j++) mv |= (i32)q[j] != p[j];
        if (!mv) continue;
        i64* const to = sum.p + o + k * n;
        for (sz j = 0; j < n; j++) to[j] += q[j];
        cnt[r + k]++;
      }
      o += m * n, r += m;
    }
  }
  static i64 fdiv(i64 a, i64 b) { return a / b - (a % b < 0); }
  i32 mean(i64 a, i64 c) const {
    if (!kind) return (i32)fdiv(a, c);
    if (kind == 1) return (i32)fdiv(a + c / 2, c);
    const i64 q = fdiv(a, c), r = 2 * (a - q * c);
    return (i32)(q + (r > c || (r == c && (q & 1))));
  }
  // the round done: the start of the next one's
  void next() {
    if (!was.size()) return;  // (no model took it: ls's without a lossless image)
    const bool first = !on;  // (from the plain start: far off, that change no trend)
    if (!on) cur.swap(was);
    if (vel.empty()) vel.fill(cur.size(), 0);
    sz o = 0, r = 0;
    Buf<i64> a, c;  // (each decision's rows known: their values summed, their number)
    a.Init(), c.Init();
    for (const PriorSec& s : sec) {
      const sz n = (sz)s.n, h = s.rows / 2, per = (sz)s.per;
      for (sz k = 0; k < s.rows; k++) {
        if (!cnt[r + k]) continue;
        for (sz j = o + k * n; j < o + k * n + n; j++) {
          const i64 d = (i64)mean(sum[j], cnt[r + k]) - cur[j] + (((i64)vel[j] * 3) >> 2);
          const i32 v = (i32)Max<i64>(lo, Min<i64>(hi, cur[j] + d));
          vel[j] = first ? 0 : v - cur[j], cur[j] = v;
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
      o += s.rows * n, r += s.rows;
    }
    a.Quit(), c.Quit();
    memset(sum.p, 0, sum.size() * sizeof *sum.p), memset(cnt.p, 0, cnt.size() * sizeof *cnt.p);
    was.clear();
  }
};

}  // namespace pjpg_fw
#include "cstart.inc"
namespace pjpg_fw {
// The tables, by family (Model's kFam_ numbers): the mixers' (jp_FAM), the
// APMs' (ja_FAM), the counters' (jc_FAM: cstart.inc), and the fits' (jp_fits)
struct PriorTrain {
  static constexpr int N = 16;
  Gate g;
  bool count;  // the models tell what their counters saw
  bool learn;  // the round's models tell what they learnt, and the values' final mixers learn at their full rate in every class
  bool kept;   // (their rows of planes that take kept parts alone)
  PriorTab jp[N], ja[N], fits;
  PriorCnt jc[N];
};
// pjpg p's, which the compressor's models then start from in place of
// prior.inc's (null: not that run)
static PriorTrain* prior_train;
}  // namespace pjpg_fw
