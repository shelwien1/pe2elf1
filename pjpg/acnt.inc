// acnt.inc -- the counter of coder0i (../coder0i: counter.inc), as the byte
// model (bm.inc) can afford it: a counter that learns its own rate and
// how far its probability is to be trusted, in 24 bytes and products of 32
// bits, eight side by side, the same from every build.
//
//   P = mw / 2 + (1 - mw) q,   z = K stretch(P)
//
// q is the share of bits 0 among those seen, each weighing (1 - r) of the
// one after: with n the bits' weight, n' = (1 - r) n + 1, q' = q + (t - q) /
// n' (t: the bit is 0). Learnt for each counter:
//   - u = ln r, by a Newton step on the loss: with the derivatives by u
//       l = -dn/du,  l' = (1 - r) l + r n
//       g =  dq/du,  g' = g (1 - 1/n') + (t - q) l' / n'^2
//     and d = dz/du = K (1 - mw) g / (P (1 - P)): D and R the sums, each
//     forgetting, of e d and (e d)^2, and u += NW D / (R + INC);
//   - K, by a Kalman filter of its own (kalman.inc's with one weight), whose
//     input is stretch(P).
// The error e is the counter's own and, for the most part, the final
// mixer's, chained through the mixers' weights.
//
// Of coder0i's counter this leaves out what gained nothing here: a second
// rate for the other bit, mw learnt (a constant gains the same, most of the
// whole), the second derivatives, step limits by age. With them, 92 bytes
// and 64-bit products, program files came out 0.07 % larger, a text 0.04 %
// smaller.
//
// (Which counters are these: bm.inc. In the image families all of them were
// tried so, and gained 0.05 % at the most, for six times the memory: a
// photograph's statistics are still, and a long mean is all they need.)

namespace pjpg_fw {

enum { AC_L = 8 };  // the lanes
// The numbers (fitted on raw data, bm.inc's): mw Q16; NW Q13 and INC Q16, a
// step's most Q13; the decays of D (Q16) and R (a shift); K's gain (Q5), its
// variance at the start and the noise a bit adds (Q19), K at the start
// (Q26), the least stretch it learns from (Q12); of 256 the final error's
// share in K's error and in u's
enum {
  AC_MW = 9568, AC_NW = 573, AC_INC = 2005, AC_ST = 565, AC_M1 = 1357, AC_M2 = 11,
  AC_KG = 146, AC_P0 = 35651, AC_QK = 9, AC_K0 = 46325249, AC_KMAX = (2 << 26) - 1, AC_JMIN = 563, AC_EK = 212, AC_EU = 215
};
// u is ln(256 r) in Q13: r from 1/256 to 0.6 (e^(644/128) / 256), where it starts
enum { AC_UMAX = 644 * 64 };

// A cell's words: q (Q16) and n (Q8, 1 to 256) in the high half; l (Q8, n at
// most) and g (Q15); u and p, K's variance (Q19); K (Q26); D; R (Q16)
struct ac_cell {
  u32 w[6];
};
// the words of eight cells, by word
typedef u32 ac_words[6][AC_L];
#ifdef PJPG_AVX2
static INLINE void ac_flip(__m256i* v) {
  const __m256i a = _mm256_unpacklo_epi32(v[0], v[1]), b = _mm256_unpackhi_epi32(v[0], v[1]), c = _mm256_unpacklo_epi32(v[2], v[3]), d = _mm256_unpackhi_epi32(v[2], v[3]);
  v[0] = _mm256_unpacklo_epi64(a, c), v[1] = _mm256_unpackhi_epi64(a, c), v[2] = _mm256_unpacklo_epi64(b, d), v[3] = _mm256_unpackhi_epi64(b, d);
}
static INLINE void ac_get(ac_words& o, ac_cell* const* at) {
  auto two = [](const u32* a, const u32* b) { return _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)a)), _mm_loadu_si128((const __m128i*)b), 1); };
  __m256i v[4];
  for (int i = 0; i < 4; i++) v[i] = two(at[i]->w, at[i + 4]->w);
  ac_flip(v);
  for (int i = 0; i < 4; i++) _mm256_store_si256((__m256i*)o[i], v[i]);
  for (int i = 0; i < 4; i++) v[i] = two(at[i]->w + 2, at[i + 4]->w + 2);  // (words 2 to 5)
  ac_flip(v);
  _mm256_store_si256((__m256i*)o[4], v[2]), _mm256_store_si256((__m256i*)o[5], v[3]);
}
static INLINE void ac_put(const ac_words& o, ac_cell* const* at) {
  __m256i v[4], u[4];
  for (int i = 0; i < 4; i++) v[i] = _mm256_load_si256((const __m256i*)o[i]), u[i] = _mm256_load_si256((const __m256i*)o[i + 2]);
  ac_flip(v), ac_flip(u);
  for (int i = 0; i < 4; i++) {
    _mm_storeu_si128((__m128i*)at[i]->w, _mm256_castsi256_si128(v[i])), _mm_storeu_si128((__m128i*)(at[i]->w + 2), _mm256_castsi256_si128(u[i]));
    _mm_storeu_si128((__m128i*)at[i + 4]->w, _mm256_extracti128_si256(v[i], 1)), _mm_storeu_si128((__m128i*)(at[i + 4]->w + 2), _mm256_extracti128_si256(u[i], 1));
  }
}
#else
static INLINE void ac_get(ac_words& o, ac_cell* const* at) {
  for (int j = 0; j < 6; j++)
    for (int i = 0; i < AC_L; i++) o[j][i] = at[i]->w[j];
}
static INLINE void ac_put(const ac_words& o, ac_cell* const* at) {
  for (int j = 0; j < 6; j++)
    for (int i = 0; i < AC_L; i++) at[i]->w[j] = o[j][i];
}
#endif
// (the loops over the lanes: in vectors where the compiler, by its own
// account of the cost, would not)
#ifdef __clang__
#define AC_LANES _Pragma("clang loop vectorize(enable) vectorize_width(8) interleave_count(1)") for (int i = 0; i < AC_L; i++)
#else
#define AC_LANES for (int i = 0; i < AC_L; i++)
#endif

struct ac_tabs {
  u32 st[4096];   // by q's 12 bits: stretch(P), Q12, and (1 - mw) / (P (1 - P)), Q11, in the high half
  u32 r[645];     // by u / 64: r, Q16
  u16 m[4097];    // by n in 1/16: 1 / n, Q16
  void Init() {
    for (u32 i = 0; i < 4096; i++) {
      const u32 P = AC_MW / 2 + (u32)(((u64)(65536 - AC_MW) * (2 * i + 1)) >> 13);
      st[i] = (u32)(u16)(i16)(pj_st16[P >> 4] * 16) | (u32)(((u64)(65536 - AC_MW) << 27) / ((u64)P * (65536 - P))) << 16;
    }
    u64 e = 1 << 24;  // (e^(i / 128) / 256, Q32)
    for (int i = 0; i < 645; i++) r[i] = (u32)((e + (1 << 15)) >> 16), e = (e * 1082163286u) >> 30;  // (e^(1/128), Q30)
    m[0] = 65535;
    for (u32 i = 1; i <= 4096; i++) m[i] = (u16)(i <= 16 ? 65535 : ((1u << 20) + i / 2) / i);
  }
};
static ac_tabs ac_make_tabs() {
  ac_tabs t;
  t.Init();
  return t;
}
static const ac_tabs ac_tab = ac_make_tabs();

// A decision's counters: at[i] the cells, on[i] -1 where the cell has been
// learnt (else 0: what it holds is another context's), z[i] the outputs,
// stretched, of P(0)
struct ac_bank {
  ac_cell* at[AC_L];
  alignas(32) i32 on[AC_L], z[AC_L], st[AC_L], ds[AC_L];
  INLINE void predict() {
    alignas(32) i32 k[AC_L];
    for (int i = 0; i < AC_L; i++) st[i] = (i32)ac_tab.st[at[i]->w[0] >> 4 & 4095], k[i] = (i32)at[i]->w[3];
    AC_LANES {
      ds[i] = (i32)((u32)st[i] >> 16), st[i] = (i16)st[i];
      const i32 v = ((k[i] >> 12) * st[i] + (1 << 17)) >> 18;
      z[i] = (v < -2047 ? -2047 : v > 2047 ? 2047 : v) & on[i];
    }
  }
  // t: the bit is 0; ef: the final mixer's error (t - p, Q16), and by lane
  // its output's derivative by z (Q12)
  NOINLINE void update(i32 t, i32 ef, const i32* dy);
};

static INLINE i32 ac_clip(i32 v, i32 m) { return v < -m ? -m : v > m ? m : v; }

void ac_bank::update(i32 t, i32 ef, const i32* dy) {
  alignas(32) ac_words w;
  alignas(32) i32 q[AC_L], n[AC_L], l[AC_L], g[AC_L], u[AC_L], p[AC_L], k[AC_L], D[AC_L], R[AC_L], py[AC_L], r[AC_L], m[AC_L];
  ac_get(w, at);
  for (int i = 0; i < AC_L; i++) py[i] = pj_sq16[z[i] + 2048];
  ef >>= 1;
  AC_LANES {
    // (one not yet learnt starts here: q 1/2, n 1, u and K their starts, R 1)
    const i32 o = on[i];
    const u32 a0 = (w[0][i] & (u32)o) | (((u32)256 << 16 | 32768) & ~(u32)o), a1 = w[1][i] & (u32)o, a2 = (w[2][i] & (u32)o) | (((u32)AC_P0 << 16 | AC_UMAX) & ~(u32)o);
    q[i] = (i32)(a0 & 65535), n[i] = (i32)(a0 >> 16), l[i] = (i32)(a1 & 65535), g[i] = (i32)a1 >> 16, u[i] = (i32)(a2 & 65535), p[i] = (i32)(a2 >> 16);
    k[i] = ((i32)w[3][i] & o) | (AC_K0 & ~o), D[i] = (i32)w[4][i] & o, R[i] = ((i32)w[5][i] & o) | (65536 & ~o);
    st[i] &= o, ds[i] &= o;  // (at q 1/2 the stretch is 0; and g is)
    const i32 K = k[i] >> 12;  // Q14
    // the errors, Q13 (an output at its end, that the bit would have
    // further: none of its own)
    const i32 v = t * 65536 - py[i], a = (u32)(v + 22) > 44 ? -1 : 0, eo = (v & a) >> 3, h = (i32)(((u32)py[i] * (u32)(65536 - py[i])) >> 16) & a;
    const i32 en = (ef * ac_clip(dy[i], 32767)) >> 14;
    const i32 ek = ac_clip((eo * (256 - AC_EK) + en * AC_EK) >> 8, 32767), eu = ac_clip((eo * (256 - AC_EU) + en * AC_EU) >> 8, 32767);
    // u's sums: d Q12
    const i32 d = ac_clip((((K * ds[i]) >> 15) * g[i]) >> 13, 32767), ed = (eo * d) >> 13;
    D[i] = ac_clip(D[i] - (((D[i] >> 8) * AC_M1) >> 8) + ((eu * d) >> 9), (1 << 21) - 1);
    const i32 R1 = R[i] - (R[i] >> AC_M2) + ((ed * ed) >> 8);
    R[i] = R1 > 1 << 26 ? 1 << 26 : R1;
    // K: J its input (Q12), y = p J (Q17), s = J y (Q16), 1 / (1 + h s)
    // by the first terms of its series, h s being under 1/8
    const i32 J = st[i] < AC_JMIN && st[i] > -AC_JMIN ? 0 : st[i];
    const i32 pp = p[i] + AC_QK > AC_P0 ? AC_P0 : p[i] + AC_QK, y = (pp * J) >> 14, s = (y * J) >> 13;
    const i32 hs = (h * s) >> 16, kk = 65536 - hs + ((hs * hs) >> 16);
    const i32 k1 = k[i] + (((((((ek * (kk >> 1)) >> 15) * y) >> 7) * AC_KG)) >> 2), p1 = pp - ((((y * y) >> 14) * (i32)(((u32)h * (u32)kk) >> 16)) >> 17);
    k[i] = k1 < 0 ? 0 : k1 > AC_KMAX ? AC_KMAX : k1, p[i] = p1 < 1 ? 1 : p1;
  }
  for (int i = 0; i < AC_L; i++) {
    const u32 b = (u32)R[i] + AC_INC, s = ((u32)(D[i] < 0 ? -D[i] : D[i]) * AC_NW + b / 2) / b;
    const i32 s1 = (i32)(s > AC_ST ? AC_ST : s), v = u[i] + (D[i] < 0 ? -s1 : s1);
    u[i] = v < 0 ? 0 : v > AC_UMAX ? AC_UMAX : v;
    r[i] = (i32)ac_tab.r[u[i] >> 6];
  }
  AC_LANES {
    const u32 k0 = (u32)(65536 - r[i]);
    l[i] = (i32)((k0 * (u32)l[i] + (u32)r[i] * (u32)n[i]) >> 16), n[i] = (i32)((k0 * (u32)n[i]) >> 16) + 256;
  }
  for (int i = 0; i < AC_L; i++) m[i] = ac_tab.m[(n[i] + 8) >> 4];
  AC_LANES {
    const i32 dq = (((t * 65535 - q[i]) >> 2) * m[i]) >> 14, y = (i32)(((u32)m[i] * (u32)l[i]) >> 9), q1 = q[i] + dq;
    const i32 q2 = q1 < 0 ? 0 : q1 > 65535 ? 65535 : q1;
    const i32 g1 = ac_clip(g[i] - ((g[i] * (m[i] >> 1)) >> 15) + (((dq >> 1) * (y > 32767 ? 32767 : y)) >> 15), 32767);
    w[0][i] = (u32)q2 | (u32)n[i] << 16, w[1][i] = (u32)l[i] | (u32)g1 << 16, w[2][i] = (u32)u[i] | (u32)p[i] << 16;
    w[3][i] = (u32)k[i], w[4][i] = (u32)D[i], w[5][i] = (u32)R[i];
  }
  ac_put(w, at);
}
#undef AC_LANES

}  // namespace pjpg_fw
