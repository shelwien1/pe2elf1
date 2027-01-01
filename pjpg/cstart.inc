// The counters' trained start (archive version 153; prior.inc's jc_FAM):
// where a photograph's counters begin, in place of a probability of 1/2
// that nothing has moved.
//
// What a context's bits are in most images its counter need not learn again
// in each. How sure it is of them to begin with is what the images differ
// by: a counter whose share of ones is alike in all of them starts as one
// that has seen 16 bits, one that is another in each as one that has seen 1,
// so that it goes where its image is after a few.
//
// A family's counters are rows of 16 here: a value family's tables of up to
// kCsRows contexts, then its distance counters (jv_fam::cs_rows_n()); a
// count family's tables, one after another, each filled up to whole rows
// (tc_fam's). jc_FAM is the number of rows, 3 bytes, the least first; then
// for each row with a counter that does not start plain the rows passed
// over since the last such one (255: that many, and the next byte goes on)
// and its 16 counters, a byte each: 0 the plain start, else 1 + 51 k + l, a
// probability of a 1 at (l - 25) 76/256 in the logistic domain, 2^k bits
// seen.
//
// pjpg p learns it (PriorCnt) in the pass before its rounds, each image
// coded by itself: a model state counts how many ones and zeros each
// counter sees, and at its end adds to six sums of the counter's; from
// these the mean share of ones over the states and how much it varies
// between them, by moments (Kleinman's for a beta-binomial, a state of n
// bits weighing n / (n + 8)). Integers throughout, so the result does not
// depend on the threads or the machine.

namespace pjpg_fw {

constexpr sz kCsRows = 16384;  // a value table of more contexts starts plain (each reached seldom: a start gains nothing; of the JPEG families' one of ed's alone, since version 156)
enum : int { kCsLev = 51, kCsMid = 25, kCsStep = 76 };
static INLINE u32 cs_seen(u32 c) { return 1u << ((c - 1) / kCsLev); }
static INLINE u32 cs_p16(u32 c) { return pj_sq16[((int)((c - 1) % kCsLev) - kCsMid) * kCsStep + 2048]; }

// f(r, c) for each row r of p that has a start, c its 16 bytes; false where
// p is not of n rows, or broken
template <class T, class F>
bool cs_each(PriorRef<T> p, sz n, F f) {
  if (p.n < 3 || ((sz)p.p[0] | (sz)p.p[1] << 8 | (sz)p.p[2] << 16) != n) return false;
  sz r = 0;
  for (sz i = 3; i < p.n;) {
    const sz g = (sz)p.p[i++];
    r += g;
    if (g == 255) continue;
    if (r >= n || p.n - i < 16) return false;
    f(r++, p.p + i), i += 16;
  }
  return true;
}

// a counter's sums over the states that reached it, w = n / (n + 8) a
// state's weight, n its bits, x the share of ones (all but m times 2^30):
// w, w^2, w / n, w^2 / n, w x, w x^2
struct CsSum {
  i64 w, w2, v, v2, p, p2;
  u32 m;
};

struct PriorCnt {
  char name[12];   // (prior.inc's)
  bool on;         // cur is a start (else none: the plain one)
  bool fix;        // it is none, and stays so (prior.inc's nullptr)
  Buf<u8> cur;     // as prior.inc has it
  Buf<CsSum> s;
  void Init(const char* nm) {
    memset((void*)this, 0, sizeof *this);
    snprintf(name, sizeof name, "%s", nm);
  }
  void Quit() { cur.Quit(), s.Quit(); }
  template <class T>
  void from(PriorRef<T> r) {
    on = r.p != nullptr, fix = !on, cur.reserve(r.n);
    for (sz i = 0; i < r.n; i++) cur.push_back((u8)r.p[i]);
  }
  PriorRef<u8> ref() const { return {on ? cur.p : nullptr, on ? cur.size() : 0}; }

  // (under PriorTrain::g) a state's counts as it ends: c[2 i + b] the bits b
  // of counter i, of n rows
  void add(const u32* c, sz n) {
    if (s.empty()) s.fill(n * 16, CsSum{});
    for (sz i = 0; i < n * 16; i++, c += 2) {
      const u64 k = (u64)c[0] + c[1];
      if (!k) continue;
      const i64 w = (i64)((k << 30) / (k + 8)), v = (i64)(((u64)1 << 30) / (k + 8)), x = (i64)(((u64)c[1] << 30) / k), p = (w * x) >> 30;
      CsSum& t = s[i];
      t.w += w, t.w2 += (w * w) >> 30, t.v += v, t.v2 += (w * v) >> 30, t.p += p, t.p2 += (p * x) >> 30, t.m++;
    }
  }
  // the byte of a counter: none where fewer than two states reached it
  static u8 code(const CsSum& t) {
    if (t.m < 2) return 0;
    // (from here on times 2^20)
    const i64 one = 1 << 20, W = t.w >> 10, P = t.p >> 10, V = t.v >> 10;
    const i64 m = (P << 20) / W, var = Max<i64>(0, (t.p2 >> 10) - ((m * P) >> 20));
    const i64 a = W - ((t.w2 >> 10) << 20) / W, b = V - ((t.v2 >> 10) << 20) / W;
    // the share of ones, half an image at 1/2 added
    const i64 p = ((P + one / 4) << 20) / (W + one / 2), pq = Max<i64>(1, (p * (one - p)) >> 20);
    // the states' correlation (1: each its own; 0: all alike), three images
    // of 0.3 added; from it how many bits the start counts as: 1 / rho - 1,
    // the nearest of 1, 2, 4, 8 and 16 as ratios
    const i64 rho = (((var << 20) / pq - b + one * 9 / 10) << 20) / (a - b + 3 * one);
    const int k = (rho < one * 41 / 100) + (rho < one * 26 / 100) + (rho < one * 15 / 100) + (rho < one * 81 / 1000);
    int l = 0;
    while (l < kCsLev - 1 && p >> 4 >= pj_sq16[(l - kCsMid) * kCsStep + kCsStep / 2 + 2048]) l++;
    return k || l != kCsMid ? (u8)(1 + k * kCsLev + l) : (u8)0;
  }
  // the pass done: the start learnt
  void learnt() {
    if (fix || s.empty()) return;
    const sz n = s.size() / 16;
    cur.clear(), on = true;
    for (int i = 0; i < 24; i += 8) cur.push_back((u8)(n >> i));
    for (sz r = 0, g = 0; r < n; r++, g++) {
      u8 c[16];
      bool any = false;
      for (int i = 0; i < 16; i++) c[i] = code(s[r * 16 + i]), any |= c[i] != 0;
      if (!any) continue;
      for (; g >= 255; g -= 255) cur.push_back(255);
      cur.push_back((u8)g), cur.append(c, 16), g = (sz)0 - 1;
    }
    s.Quit(), s.Init();
  }
};
}  // namespace pjpg_fw
