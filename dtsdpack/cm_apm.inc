// cm_apm.inc -- cm.inc's cm_apm: an interpolated APM, and its count limit by rate.

// an APM's count limit by its rate (1-CM_APM_RATE_MAX)
constexpr int cm_apm_limit(int rate) {
  return rate >= CM_APM_RATE_MAX ? CM_APM_CTOP : rate >= CM_APM_RATE_FULL ? CM_APM_CMAX
         : (1 << rate) - 2 < 1 ? 1 : (1 << rate) - 2;
}
// an APM's bucket: its value (less the identity's, in 2^-CM_APM_FBITS of a 4096th) and its count, side by side (a
// decision's two buckets in one cache line, mostly, and one page: the tables' pages a short stream touches fewer)
struct cm_apme {
  i16 t;
  u16 c;
};
struct cm_apm {
  rp<cm_apme> e;
  int idx, bkt, q;
  u16 ident[CM_QMAX];
  void init(rp<cm_apme> tab, int qq) {
    int j;
    e = tab;
    idx = 0;
    bkt = 0;
    q = cm_apm_q(qq);
    for(j = 0; j < q; j++) {
      int x = j * (1 << CM_SBITS) / (q - 1) - CM_STMAX - 1;
      ident[j] = (u16)cm_squash(x);
    }
  }
  INLINE int pp(int pr, u32 ctx) { return pps(cm_stretch(pr), ctx); }
  // the same by pr's stretch, st
  INLINE int pps(int st, u32 ctx) {
    int s = st + CM_STMAX;
    int pos = s * (q - 1);
    int w = (pos & ((1 << CM_SBITS) - 1)) >> (CM_SBITS - CM_APM_WBITS);
    bkt = pos >> CM_SBITS;
    idx = (int)(ctx * (u32)q) + bkt;
    constexpr int F = CM_APM_FBITS;
    return ((((int)ident[bkt] << F) + e[idx].t) * ((1 << CM_APM_WBITS) - w) + (((int)ident[bkt + 1] << F) + e[idx + 1].t) * w) >>
           (CM_APM_WBITS + F);
  }
  // (since format 252 the step rounded to nearest, not floored: floored, it left a bucket's value half a unit a step
  // under, at the limit of 255 counts on average 128/4096 under the odds of its decisions' 0s; and the values with
  // CM_APM_FBITS more bits, the limit CM_APM_CMAX, 2047, past rate 8, not 255: the 12 test pieces without their WAVs
  // 416 bytes smaller rounded (the HF VQ bits' APMs, code_hfvq_nw()'s, 95 more), 190 more by the bits and the limit;
  // by the limit alone 184 bigger, its steps rounding to nothing; since format 258 smn's APM 1 to CM_APM_CTOP, 8191:
  // the corpus's runs without their WAVs 393 bytes smaller, the pieces 9; its APM 2 so 4485 and 92 bigger)
  INLINE void upd1(int i, int b, int g, int lim) {
    constexpr int F = CM_APM_FBITS;
    cm_apme& x = e[i];
    int k = x.c;
    int v = ((int)ident[b] << F) + x.t;
    x.c = (u16)(k + (k < lim));
    v += (((g << F) - v) * cm_arec[k] + (1 << (CM_CBITS - 1))) >> CM_CBITS;
    x.t = (i16)(v - ((int)ident[b] << F));
  }
  INLINE void upd(int bit, int lim) {
    int g = bit ? 0 : CM_PONE;
    upd1(idx, bkt, g, lim);
    upd1(idx + 1, bkt + 1, g, lim);
  }
};
