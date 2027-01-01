// kalman.inc -- the mixers and the last stage of coder0i (../coder0i:
// mixn.inc, sse.inc), in this program's formats: the weights of a mixer's
// row, and the points of an SSE's, learnt by an extended Kalman filter, in
// integers that every build computes alike.
//
// A stretch (a logit) is in 1/256 of a natural unit, within 2047, as
// everywhere here; a probability P(1) in 16 bits.
//
// --- The mixer (coder0i's MixN)
//
//   z = sum_i w_i x_i,   p = squash(z)
//
// with a row's weights w and their covariance P. An event of a bit b, the
// row's error e and information h (km_event):
//
//   q = P x,   s = x' q,   k = 1 / (1 + h s)
//   w += GAIN k e q,   P -= h k q q'
//
// and at one decision in 16 the row's variances grow by a share of what
// they started with, up to that (km_noise()). So every weight has a rate of
// its own, by how much the row has seen of its input and of those that go
// along with it, where the mixers before had one for all. coder0i's weights
// are a softmax times a gain, and a bias: positive, their sum 1. Here they
// are free (x holds the bias): of a counter's inputs many are taken off (a
// fast counter's from a slow one's), and the softmax took 0.1 to 0.3 % more
// of every family.
//
// Formats: w Q24, within 4; q Q(PQ + 8); s, k, h Q20; e Q16; P 16 bits, Q
// PQ (17: under 1/4; 19: under 1/16; the update's own rounding is what
// matters less than the noise: 32 bits took 0.002 % less, for five times the
// time). P is kept whole (N x N), two rows woven together (km_at()), so that
// P x is a sum of their vectors by one vpmaddwd each; and its step is the
// product of a vector by itself, u u' 2^-15, u = q sqrt(h k), one vpmulhrsw
// each, which leaves it symmetric to the bit.
//
// --- The SSE
//
// A row of KS_N points over the input's stretch, one a natural unit; the
// output is the stretch between the two about it, by their shares. Each
// point is a stretch t and its variance v, and the two are learnt as the
// weights of a mixer whose inputs are the shares, the covariance between
// points left out. (coder0i's points are adaptive counters, 60 bytes each:
// they took as much as this program's APMs of before, these 0.01 % less.)

namespace pjpg_fw {

enum { KM_WQ = 24, KM_WMAX = 4 << KM_WQ, KM_SQ = 20 };
// the first mixers' covariances' Q, and a final one's; and what km_noise()
// adds: a 2^-9 of a start's variance, a 2^-13
enum { KM_Q1 = 17, KM_Q2 = 19, KM_N1 = 9, KM_N2 = 13 };
template <int N>
static constexpr int km_at(int i, int j) {
  return (i >> 1) * 2 * N + 2 * j + (i & 1);
}

// A covariance starts as the family's trained one of the decision's slot
// (prior.inc's jc_FAM: Q20, the lower half by rows), or as the plain one, no
// covariance and each weight's variance the same: the first mixers' 0.03,
// the final ones' 0.01
enum { KM_P0 = 31457, KM_PF = 10486 };
constexpr sz km_half(int n) { return (sz)n * (sz)(n + 1) / 2; }

// the diagonal c of a row's start from s (null: plain), of whose N inputs
// those from n on have the plain one's
template <int N, int PQ>
static INLINE void km_diag(i32* c, const i32* s, int n, i32 plain) {
  for (int i = 0; i < N; i++) {
    const i32 v = (s && i < n && s[km_half(i) + (sz)i] > 0 ? s[km_half(i) + (sz)i] : plain) >> (KM_SQ - PQ);
    c[i] = v < 1 ? 1 : v > 32767 ? 32767 : v;
  }
}
// a row's covariance made (its memory zeros until then: P[0] 0)
template <int N, int PQ>
static NOINLINE void km_open(i16* P, const i32* c, const i32* s, int n) {
  for (int i = 0; i < N; i++) {
    for (int j = 0; j < i; j++) P[km_at<N>(i, j)] = P[km_at<N>(j, i)] = (i16)(s && i < n ? s[km_half(i) + (sz)j] >> (KM_SQ - PQ) : 0);
    P[km_at<N>(i, i)] = (i16)c[i];
  }
}
// at a decision in 16 (km_tick()): the variances up by a 2^-NS of their
// start's, and a unit at least
template <int N, int NS>
static INLINE void km_noise(i16* P, const i32* c) {
  for (int i = 0; i < N; i++) {
    i16& d = P[km_at<N>(i, i)];
    const i32 g = c[i] >> NS, v = d + (g < 1 ? 1 : g);
    d = (i16)(v > c[i] ? c[i] : v);
  }
}
// which these are: by a congruential sequence, not each 16th (of a byte's
// eight decisions the same one would be the 16th always, and the rows of the
// others never took any)
static INLINE bool km_tick(u32& n) {
  n = n * 0x2C9277B5u + 0x2545F491u;
  return !(n >> 28);
}
// (of the same draw: one in KM_SKIP, others' bits than km_tick()'s)
enum { KM_SKIP = 4, KM_ELOW = 2048 };
static INLINE bool km_some(u32 n) { return !(n >> 24 & (KM_SKIP - 1)); }
// (pjpg p) how much a weight has learnt, 0 to 1024: what is gone of its
// variance v that started at c
static INLINE u32 km_gone(i32 v, i32 c) {
  const i32 g = 1024 - v * 1024 / c;
  return g < 0 ? 0 : (u32)g;
}
// (pjpg p) how much a row has learnt, 0 to 1024: what is gone of its
// weights' start variances; and the covariance about its start a, told in
// Q26: its own and what the weights moved by
template <int N>
static u32 km_seen(const i16* P, const i32* c) {
  i32 s = 0;
  for (int i = 0; i < N; i++) s += P[km_at<N>(i, i)] * 1024 / c[i];
  return (u32)(1024 - s / N);
}
template <int N, int PQ>
static void km_moment(i64* m, const i16* P, const i32* w, const i32* a) {
  for (int i = 0; i < N; i++)
    for (int j = 0; j <= i; j++) *m++ = P[km_at<N>(i, j)] * (1 << (26 - PQ)) + (((i64)w[i] - a[i]) * ((i64)w[j] - a[j]) >> 22);
}

// a mixer's output: sum w x, a stretch
template <int N>
static INLINE i32 km_dot(const i32* w, const i32* x, i32 add = 0) {
#ifdef PJPG_AVX2
  __m256i s = _mm256_setzero_si256();
  for (int i = 0; i < N; i += 8) {
    const __m256i v = _mm256_srai_epi32(_mm256_loadu_si256((const __m256i*)(w + i)), KM_WQ - 16);
    s = _mm256_add_epi32(s, _mm256_srai_epi32(_mm256_mullo_epi32(v, _mm256_loadu_si256((const __m256i*)(x + i))), 4));
  }
  __m128i h = _mm_add_epi32(_mm256_castsi256_si128(s), _mm256_extracti128_si256(s, 1));
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0x4E));
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0xB1));
  i32 t = _mm_cvtsi128_si32(h);
#else
  i32 t = 0;
  for (int i = 0; i < N; i++) t += ((w[i] >> (KM_WQ - 16)) * x[i]) >> 4;
#endif
  t = (t + add) >> 12;
  return t < -2047 ? -2047 : t > 2047 ? 2047 : t;
}

// the same of K rows (3 or 4), y[0..3] (of 3 the last the caller's); add: to each sum,
// Q12 of a stretch (what the rows' weights are stored without)
template <int N, int K>
static INLINE void km_dots(const i32* const* w, const i32* x, i32* y, i32 add = 0) {
#ifdef PJPG_AVX2
  __m256i s[4];
  for (int k = 0; k < 4; k++) s[k] = _mm256_setzero_si256();
  for (int i = 0; i < N; i += 8) {
    const __m256i xv = _mm256_loadu_si256((const __m256i*)(x + i));
    for (int k = 0; k < K; k++) {
      const __m256i v = _mm256_srai_epi32(_mm256_loadu_si256((const __m256i*)(w[k] + i)), KM_WQ - 16);
      s[k] = _mm256_add_epi32(s[k], _mm256_srai_epi32(_mm256_mullo_epi32(v, xv), 4));
    }
  }
  const __m256i c = _mm256_hadd_epi32(_mm256_hadd_epi32(s[0], s[1]), _mm256_hadd_epi32(s[2], s[3]));
  __m128i t = _mm_add_epi32(_mm_add_epi32(_mm256_castsi256_si128(c), _mm256_extracti128_si256(c, 1)), _mm_set1_epi32(add));
  t = _mm_max_epi32(_mm_min_epi32(_mm_srai_epi32(t, 12), _mm_set1_epi32(2047)), _mm_set1_epi32(-2047));
  _mm_storeu_si128((__m128i*)y, t);
#else
  for (int k = 0; k < K; k++) y[k] = km_dot<N>(w[k], x, add);
#endif
}
// (and a final mixer's, whose first n inputs alone are not 0: one product at
// a time, on the way to the coder sooner than in lanes)
template <int n>
static INLINE i32 km_dot1(const i32* w, const i32* x) {
  i32 t = 0;
  for (int i = 0; i < n; i++) t += ((w[i] >> (KM_WQ - 16)) * x[i]) >> 4;
  t >>= 12;
  return t < -2047 ? -2047 : t > 2047 ? 2047 : t;
}

// The error (Q16) and the information (Q20) a row learns from: its own, and
// by E2E / 256 those of the final output, chained by the weight a (Q24) the
// row's output has there. py, pf: P(1) of the row and of the final mixer.
// An output at its end (+-2047, py KM_EMIN from 0 or 1: pj_sq16) that the event would
// have further is as it is whatever the weights are: nothing learnt from it
// (else the weights of a decision that never fails went up to KM_WMAX)
enum { KM_EMIN = 22 };
struct km_event {
  i32 e;
  u32 h;
  INLINE km_event() {}
  INLINE km_event(u32 bit, u32 py) {
    const i32 v = ((i32)bit << 16) - (i32)py;
    const i32 on = -(i32)((u32)(v + KM_EMIN) > 2 * KM_EMIN);
    e = v & on, h = (u32)(((u64)py * (65536 - py)) >> 12) & (u32)on;
  }
  INLINE void chain(u32 bit, u32 pf, i32 a, int E2E) {
    const km_event f(bit, pf);
    const i32 c = a >> (KM_WQ - 12);
    const i32 ef = (c * f.e) >> 12;
    const u32 hf = (u32)((((u64)((c * c) >> 12)) * f.h) >> 12);
    e = (i32)(((i64)e * (256 - E2E) + (i64)ef * E2E) >> 8);
    h = (u32)(((u64)h * (u32)(256 - E2E) + (u64)hf * (u32)E2E) >> 8);
  }
};

// sqrt(v 2^20), v from 256 to 1023, for the covariance's step
struct km_root_t {
  i16 t[768];
  constexpr km_root_t() : t() {
    u32 r = 1 << 14;
    for (u32 i = 0; i < 768; i++) {
      const u32 v = (i + 256) * (1u << 20) + (1u << 19);
      while ((r + 1) * (r + 1) <= v) r++;
      t[i] = (i16)r;
    }
  }
};
static constexpr km_root_t km_root;

// The filter's step of a row, in three parts (of a decision's rows each part
// for all in turn, so that they do not wait for one another): q = P x and s
// (prod()), the gains (gain()), and the row learnt (put()), its weights w and
// its covariance P. x: the inputs, within 2047 (one of an edge count's within
// 8188: tc_fam::px_in()); GAIN Q8. Nothing here depends
// on the values being in bounds but how well the row learns: every sum of 32
// bits wraps alike
template <int N>
struct km_in {
  const i32* x;
#ifdef PJPG_AVX2
  enum { V = N / 8 };
  alignas(32) i32 p[N / 2];  // (x_i, x_i+1 as 16-bit lanes)
  static INLINE void pairs(i32* o, const __m256i* v) {
    const __m256i ix = _mm256_setr_epi8(0, 1, 4, 5, 8, 9, 12, 13, -1, -1, -1, -1, -1, -1, -1, -1, 0, 1, 4, 5, 8, 9, 12, 13, -1, -1, -1, -1, -1, -1, -1, -1);
    for (int j = 0; j < V; j++) {
      const __m256i t = _mm256_shuffle_epi8(v[j], ix);
      _mm_store_si128((__m128i*)(o + 4 * j), _mm_unpacklo_epi64(_mm256_castsi256_si128(t), _mm256_extracti128_si256(t, 1)));
    }
  }
  INLINE km_in(const i32* a) : x(a) {
    __m256i v[V];
    for (int j = 0; j < V; j++) v[j] = _mm256_loadu_si256((const __m256i*)(a + 8 * j));
    pairs(p, v);
  }
#else
  INLINE km_in(const i32* a) : x(a) {}
#endif
};
template <int N, int PQ>
struct km_step {
  static_assert(PQ & 1, "km_step: (h k) 2^-(PQ + 41) has a whole root");
#ifdef PJPG_AVX2
  enum { V = N / 8 };
  __m256i q[V];
#else
  i32 q[N];
#endif
  u32 big;         // (0: q is 0)
  int sh, rt, ru;  // q's exponent: q 2^sh Q(PQ + 8); the shifts of the weights' step and of u (over 30: no step)
  i32 gm, hr;      // the gain and sqrt(h k), 15 bits
  u32 s;           // Q20
  INLINE void prod(const i16* P, const km_in<N>& in) {
    i32 sm;
#ifdef PJPG_AVX2
    __m256i t[V], o = _mm256_setzero_si256();
    for (int j = 0; j < V; j++) t[j] = _mm256_setzero_si256();
    for (int i = 0; i < N / 2; i++) {
      const __m256i xx = _mm256_set1_epi32(in.p[i]);
      for (int j = 0; j < V; j++) t[j] = _mm256_add_epi32(t[j], _mm256_madd_epi16(xx, _mm256_load_si256((const __m256i*)(P + (i * V + j) * 16))));
    }
    for (int j = 0; j < V; j++) o = _mm256_or_si256(o, _mm256_xor_si256(t[j], _mm256_srai_epi32(t[j], 31)));
    __m128i u = _mm_or_si128(_mm256_castsi256_si128(o), _mm256_extracti128_si256(o, 1));
    u = _mm_or_si128(u, _mm_shuffle_epi32(u, 0x4E));
    big = (u32)_mm_cvtsi128_si32(_mm_or_si128(u, _mm_shuffle_epi32(u, 0xB1)));
    sh = 17 - __builtin_clz(big | 1);
    // (a shift left by none more than 15, right by none less than 0)
    const __m128i cl = _mm_cvtsi32_si128(sh < 0 ? -sh : 0), cr = _mm_cvtsi32_si128(sh < 0 ? 0 : sh);
    __m256i a = _mm256_setzero_si256();
    for (int j = 0; j < V; j++) {
      q[j] = _mm256_sra_epi32(_mm256_sll_epi32(t[j], cl), cr);
      a = _mm256_add_epi32(a, _mm256_mullo_epi32(q[j], _mm256_loadu_si256((const __m256i*)(in.x + 8 * j))));
    }
    __m128i h = _mm_add_epi32(_mm256_castsi256_si128(a), _mm256_extracti128_si256(a, 1));
    h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0x4E));
    sm = _mm_cvtsi128_si32(_mm_add_epi32(h, _mm_shuffle_epi32(h, 0xB1)));
#else
    for (int j = 0; j < N; j++) q[j] = 0;
    for (int i = 0; i < N; i++)
      for (int j = 0; j < N; j++) q[j] += P[km_at<N>(i, j)] * in.x[i];
    big = 0;
    for (int j = 0; j < N; j++) big |= (u32)(q[j] ^ (q[j] >> 31));
    sh = 17 - __builtin_clz(big | 1), sm = 0;
    for (int j = 0; j < N; j++) q[j] = sh < 0 ? q[j] << -sh : q[j] >> sh, sm += q[j] * in.x[j];
#endif
    const i64 s1 = sm <= 0 ? 0 : ((i64)sm << (sh + 16)) >> (PQ + 12);
    s = s1 > (1 << 30) ? 1u << 30 : (u32)s1;
  }
  // (all: the decision is one in KM_SKIP. An event of little information
  // for the row, h s under 2^-5, takes the covariance's step at these alone,
  // as of KM_SKIP times h: the same to first order, and 0.002 % of the
  // archives)
  INLINE void gain(const km_event& ev, i32 GAIN, bool all) {
    auto inv = [](u32 hs) { return (1u << 31) / (((1u << 20) + hs) >> 9); };  // 1 / (1 + h s)
    const u32 hs = (u32)(((u64)ev.h * s) >> 20), k = inv(hs);
    const bool few = hs < 1 << 15;
    const u32 h2 = few ? ev.h * KM_SKIP : ev.h, k2 = few ? inv(hs * KM_SKIP) : k;
    // the gain gm 2^(gs - 44), and sqrt(h k) = hr 2^(he - 20)
    const i64 g = (i64)ev.e * (i64)k * GAIN;                          // Q44
    const u64 ag = (u64)(g < 0 ? -g : g), hk = ((u64)h2 * k2) | 1;  // Q40
    const int gs = 49 - __builtin_clzll(ag | 1), he = (35 - __builtin_clzll(hk)) >> 1;
    const i32 am = (i32)(gs < 0 ? ag << -gs : ag >> gs);
    gm = g < 0 ? -am : am;
    hr = km_root.t[(he < 0 ? hk << (-2 * he) : hk >> (2 * he)) / (1u << 20) - 256];
    rt = PQ + 28 - gs - sh, ru = (PQ + 41) / 2 - he - sh;
    rt = rt < 1 ? 1 : rt, ru = few && !all ? 31 : ru < 1 ? 1 : ru;
  }
  INLINE void put(i32* w, i16* P) {
    if (!big) return;
#ifdef PJPG_AVX2
    if (rt <= 30) {
      const __m256i vg = _mm256_set1_epi32(gm & 0xffff), rnd = _mm256_set1_epi32(1 << (rt - 1)), hi = _mm256_set1_epi32(KM_WMAX), lo = _mm256_set1_epi32(-KM_WMAX);
      const __m128i cr = _mm_cvtsi32_si128(rt);
      for (int j = 0; j < V; j++) {
        const __m256i d = _mm256_sra_epi32(_mm256_add_epi32(_mm256_madd_epi16(q[j], vg), rnd), cr);
        const __m256i v = _mm256_add_epi32(_mm256_loadu_si256((const __m256i*)(w + j * 8)), d);
        _mm256_storeu_si256((__m256i*)(w + j * 8), _mm256_max_epi32(_mm256_min_epi32(v, hi), lo));
      }
    }
    if (ru > 30) return;
    const __m256i vh = _mm256_set1_epi32(hr), rnd = _mm256_set1_epi32(1 << (ru - 1)), hi = _mm256_set1_epi32(32767), lo = _mm256_set1_epi32(-32767);
    const __m128i cr = _mm_cvtsi32_si128(ru);
    __m256i u[V], u2[V];
    for (int j = 0; j < V; j++) {
      u[j] = _mm256_sra_epi32(_mm256_add_epi32(_mm256_madd_epi16(q[j], vh), rnd), cr);
      u[j] = _mm256_max_epi32(_mm256_min_epi32(u[j], hi), lo);
      u2[j] = _mm256_blend_epi16(u[j], _mm256_slli_epi32(u[j], 16), 0xAA);
    }
    alignas(32) i32 pr[N / 2];
    km_in<N>::pairs(pr, u);
    for (int i = 0; i < N / 2; i++) {
      const __m256i uu = _mm256_set1_epi32(pr[i]);
      for (int j = 0; j < V; j++) {
        __m256i* const a = (__m256i*)(P + (i * V + j) * 16);
        _mm256_store_si256(a, _mm256_sub_epi16(_mm256_load_si256(a), _mm256_mulhrs_epi16(u2[j], uu)));
      }
    }
#else
    if (rt <= 30)
      for (int j = 0; j < N; j++) {
        const i32 v = w[j] + ((q[j] * gm + (1 << (rt - 1))) >> rt);
        w[j] = v < -KM_WMAX ? -KM_WMAX : v > KM_WMAX ? KM_WMAX : v;
      }
    if (ru > 30) return;
    i32 u[N];
    for (int j = 0; j < N; j++) {
      const i32 v = (q[j] * hr + (1 << (ru - 1))) >> ru;
      u[j] = v < -32767 ? -32767 : v > 32767 ? 32767 : v;
    }
    for (int i = 0; i < N; i++)
      for (int j = 0; j < N; j++) P[km_at<N>(i, j)] = (i16)(P[km_at<N>(i, j)] - ((u[i] * u[j] + (1 << 14)) >> 15));
#endif
  }
};
// a row alone
template <int N, int PQ>
static INLINE void km_update(i32* w, i16* P, const i32* x, const km_event& ev, i32 GAIN) {
  km_step<N, PQ> t;
  t.prod(P, km_in<N>(x)), t.gain(ev, GAIN, true), t.put(w, P);
}

// What a decision's rows start with: the diagonals of the first mixers' and
// the final one's covariances, and all of them (c, cf: null: no others), of
// the first n inputs
struct km_start {
  const i32 *d, *df, *c, *cf;
  int n;
};
// A decision learnt: the bit, p the final mixer's P(1); the K first mixers'
// rows w and P, x their inputs, y their outputs; the final one's wf and pf, y
// its inputs; the gains KG and KF, Q8, and the share KE of 256 of the final
// error in the first ones' (km_event::chain()); nd km_tick()'s. Whether a
// row was the first time taken
template <int N, int K>
static NOINLINE bool km_learn(u32 bit, u32 p, i32* const* w, i16* const* P, const i32* x, i32* wf, i16* pf, const i32* y, const km_start& st, i32 KG, i32 KE, i32 KF, u32& nd) {
  const bool noise = km_tick(nd), all = km_some(nd);
  // (archive version 153: an error under 1/32 teaches at one in KM_SKIP
  // alone, KM_SKIP times as much: 2 to 11 % less time, archives the same
  // within 0.001 %)
  if ((bit ? 65536 - p : p) < KM_ELOW) {
    if (nd >> 20 & (KM_SKIP - 1)) return false;
    KG *= KM_SKIP, KF *= KM_SKIP;
  }
  bool made = false;
  km_event ev[K];
  for (int k = 0; k < K; k++) {
    ev[k] = km_event(bit, pj_sq16[y[k] + 2048]), ev[k].chain(bit, p, wf[k], KE);
    if (UNLIKELY(!P[k][0])) km_open<N, KM_Q1>(P[k], st.d, st.c, st.n), made = true;
  }
  if (UNLIKELY(!pf[0])) km_open<8, KM_Q2>(pf, st.df, st.cf, 8);
  // (each part of the step for all rows in turn)
  km_step<N, KM_Q1> t[K];
  km_step<8, KM_Q2> f;
  const km_in<N> in(x);
  for (int k = 0; k < K; k++) t[k].prod(P[k], in);
  f.prod(pf, km_in<8>(y));
  for (int k = 0; k < K; k++) t[k].gain(ev[k], KG, all);
  f.gain(km_event(bit, p), KF, all);
  for (int k = 0; k < K; k++) t[k].put(w[k], P[k]);
  f.put(wf, pf);
  if (UNLIKELY(noise)) {
    for (int k = 0; k < K; k++) km_noise<N, KM_N1>(P[k], st.d);
    km_noise<8, KM_N2>(pf, st.df);
  }
  return made;
}

// --- the SSE's rows: KS_N points, each t (Q20) and v (Q32, under 1/16),
// kept as what they are off the plain start's (the identity, and KS_V0), so
// that rows start as zeros
enum { KS_N = 17, KS_TQ = 12, KS_VQ = 20, KS_VMAX = (1 << 28) - 1, KS_NOISE = 1 << 9, KS_V0 = 85899346 };  // (0.02)
struct ks_pt {
  i32 t, v;
};
static INLINE i32 ks_ident(int j) { return (j - 8) * (1 << 20); }
// a point from its trained start (prior.inc's ja_FAM), 16 bits each: the
// stretch in Q12 + 32768, the variance in Q20; ks_plain_t and ks_plain_v:
// the plain start's, as those are told
static constexpr i32 ks_plain_t(int j) { return j == KS_N - 1 ? 65535 : 32768 + (j - 8) * (1 << KS_TQ); }
static constexpr i32 ks_plain_v = ((KS_V0 >> 4) + 128) >> 8;
static INLINE ks_pt ks_start(int j, u32 t, u32 v) {
  return {((i32)t - 32768) * (1 << (20 - KS_TQ)) - ks_ident(j), (i32)(v << (32 - KS_VQ)) - KS_V0};
}

// the output of a row at the input d (a stretch), P(1) in 16 bits
struct ks_pred {
  ks_pt* a;
  i32 t0, t1, w1;  // the two points, the share of the right one, Q8
  i32 z;           // the output, a stretch
  u32 p;
  INLINE void pp(ks_pt* row, i32 d) {
    const u32 u = (u32)(d + 2048), j = u >> 8;
    a = row + j, w1 = (i32)(u & 255);
    const i64 s = ((i64)(a[0].t + ks_ident((int)j)) * (256 - w1) + (i64)(a[1].t + ks_ident((int)j + 1)) * w1 + (1 << 19)) >> 20;
    z = s < -2047 ? -2047 : s > 2047 ? 2047 : (i32)s;
    p = pj_sq16[z + 2048];
  }
  // pf: P(1) of the coder's; GAIN Q8, E2E / 256 the share of its error
  INLINE void upd(u32 bit, u32 pf, i32 GAIN, i32 E2E) {
    const i32 y = (i32)bit << 16, e = ((y - (i32)p) * (256 - E2E) + (y - (i32)pf) * E2E) >> 8;
    const i64 h = ((u64)p * (65536 - p)) >> 12;                      // Q20
    const i64 v0 = (i64)a[0].v + KS_V0, v1 = (i64)a[1].v + KS_V0;    // Q32
    const i64 q0 = (v0 * (256 - w1)) >> 8, q1 = (v1 * w1) >> 8;
    const i64 s = (q0 * (256 - w1) + q1 * w1) >> 8, k = 65536 - ((h * s) >> 36);  // Q16: 1 - h s, h s being under 2^-6
    const i64 g = (e * k * GAIN) >> 16, hk = (h * k) >> 16;          // Q24, Q20
    a[0].t += (i32)((q0 * g + ((i64)1 << 35)) >> 36), a[1].t += (i32)((q1 * g + ((i64)1 << 35)) >> 36);
    const i64 n0 = v0 - ((((q0 * hk) >> 20) * q0 + ((i64)1 << 31)) >> 32) + KS_NOISE;
    const i64 n1 = v1 - ((((q1 * hk) >> 20) * q1 + ((i64)1 << 31)) >> 32) + KS_NOISE;
    a[0].v = (i32)((n0 > KS_VMAX ? KS_VMAX : n0) - KS_V0), a[1].v = (i32)((n1 > KS_VMAX ? KS_VMAX : n1) - KS_V0);
  }
};

}  // namespace pjpg_fw
