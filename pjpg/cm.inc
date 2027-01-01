// The adaptive counters of oggcomp's context mixing (balrogg-P-hash cm.inc),
// on 12-bit probabilities. Changed: the counters with a second, fast
// probability (cm_cnt2; cm_cnt2s keeps both stretched too; a family's ten
// of a decision in AVX2, to the same results: tc_fam::bit_x). Its mixers
// and APMs are kalman.inc's from version 152 on.

namespace pjpg_fw {

constexpr int CM_PBITS = 12;
constexpr int CM_PONE = 1 << CM_PBITS;
constexpr int CM_PHALF = CM_PONE / 2;
constexpr int CM_STMAX = 2047;
constexpr int CM_CBITS = 16;
constexpr int CM_CONE = 1 << CM_CBITS;
constexpr int CM_TMAX = 4096;
//  The tables the counters and what reads them take: the reciprocals of
//  their counts and stretch -- constants, computed as the program starts
//  and only read after, by every model at once
struct cm_tabs {
  u16 rec[CM_TMAX + 2];
  i16 st[CM_PONE + 1];  // (and one more, read in pairs)
  void Init() {
    int i;
    for(i = 0; i <= CM_TMAX + 1; i++)
      rec[i] = (u16)(CM_CONE / (i + 2));
    // (pjpg: of the squash that is a constant of tables.inc, written by
    // tools/gentab.cpp, where it was round(4096 / (1 + exp(-i/256))))
    int j = 0;
    for(i = 0; i < CM_PONE; i++) {
      while(j < 2 * CM_STMAX && pj_sq12[j] < i)
        j++;
      st[i] = (i16)(j - CM_STMAX);
    }
    st[CM_PONE] = 0;
  }
};
static cm_tabs cm_make_tabs() {
  cm_tabs t;
  t.Init();
  return t;
}
static const cm_tabs cm_tab = cm_make_tabs();
static const u16 (&cm_rec)[CM_TMAX + 2] = cm_tab.rec;
static const i16 (&cm_st)[CM_PONE + 1] = cm_tab.st;
static INLINE int cm_stretch(int p) { return cm_st[p]; }
struct cm_cnt {
  u16 p, t;
  INLINE int P() const {
    int v = t ? p >> (CM_CBITS - CM_PBITS) : CM_PHALF;
    return v < 1 ? 1 : v > CM_PONE - 1 ? CM_PONE - 1 : v;
  }
  INLINE void upd(int bit, int lim, int mw) {
    int target = bit ? mw : CM_CONE - 1 - mw;
    int cur = t ? (int)p : CM_CONE / 2;
    t = (u16)(t + (t < lim));
    p = (u16)(cur + (((target - cur) * cm_rec[t]) >> CM_CBITS));
  }
};
// a counter of a family's main tables: the adaptive-rate probability of
// cm_cnt and one more with a fixed fast rate (1/8)
struct cm_cnt2 {
  u16 p, t, q;
  INLINE int P() const {
    int v = t ? p >> (CM_CBITS - CM_PBITS) : CM_PHALF;
    return v < 1 ? 1 : v > CM_PONE - 1 ? CM_PONE - 1 : v;
  }
  INLINE int Q() const {
    int v = t ? q >> (CM_CBITS - CM_PBITS) : CM_PHALF;
    return v < 1 ? 1 : v > CM_PONE - 1 ? CM_PONE - 1 : v;
  }
  INLINE void upd(int bit, int lim, int mw) {
    int target = bit ? mw : CM_CONE - 1 - mw;
    int cur = t ? (int)p : CM_CONE / 2, cq = t ? (int)q : CM_CONE / 2;
    t = (u16)(t + (t < lim));
    p = (u16)(cur + (((target - cur) * cm_rec[t]) >> CM_CBITS));
    q = (u16)(cq + ((target - cq) >> 3));
  }
  // (archive version 153) a start of P a and count n
  INLINE void start(u16 a, u16 n) { p = q = a, t = n; }
};
// cm_cnt2 with its two probabilities kept stretched, written at each update:
// a decision reads them with the counter instead of looking them up on its
// way to the mixer (-1's counters, four a family: the origin codec's notes
// on -1's speed, 6.4)
struct cm_cnt2s {
  cm_cnt2 c;
  i16 sp, sq;  // cm_stretch(P()), cm_stretch(Q())
  INLINE int P() const { return c.P(); }
  INLINE int Q() const { return c.Q(); }
  INLINE void upd(int bit, int lim, int mw) {
    c.upd(bit, lim, mw);
    sp = cm_st[c.P()];
    sq = cm_st[c.Q()];
  }
};

}  // namespace pjpg_fw
