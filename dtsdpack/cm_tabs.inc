// cm_tabs.inc -- cm.inc's cm_tabs: the tables the counters, APMs and mixers read; cm_make_tabs()
// makes them.

//  The tables the counters, APMs and mixers read: the reciprocals of their
//  counts and squash and stretch -- constants, computed as the program
//  starts and only read after, by every model at once; squash's from
//  cm_sq.inc, which holds the values the start made with exp() (its 4095
//  calls 0.3 million instructions of every run's start)
#include "cm_sq.inc"
struct cm_tabs {
  u16 rec[CM_TMAX + 2];
  u16 arec[CM_APM_CMAX + 2];
  u16 mrec[CM_AMAX + 2];
  i16 st[CM_PONE + 1];  // (and one more, read in pairs)
  u16 sq[2 * CM_STMAX + 1];
  i16 ss[2 * CM_STMAX + 1];  // (st of sq clipped to 1 .. CM_PONE - 1: a mixer's output as the next one's input)
  void Init() {
    int i;
    for(i = 0; i <= CM_TMAX + 1; i++)
      rec[i] = (u16)(CM_CONE / (i + 2));
    //  (by floats, eight at once, not an integer division each: the same, a quotient that's no
    //  integer being 1 / (i + 2) or more under the next one, its rounding 2^-8 of that at most)
    for(i = 0; i <= CM_APM_CMAX + 1; i++)
      arec[i] = (u16)(int)((float)CM_CONE / (float)(i + 2));
    for(i = 0; i <= CM_AMAX + 1; i++)
      mrec[i] = (u16)((CM_CONE - 1) / (i + 1));
    memcpy(sq, CM_SQ, sizeof sq);
    int j = 0;
    for(i = 0; i < CM_PONE; i++) {
      while(j < 2 * CM_STMAX && sq[j] < i)
        j++;
      st[i] = (i16)(j - CM_STMAX);
    }
    st[CM_PONE] = 0;
    for(i = 0; i <= 2 * CM_STMAX; i++)
      ss[i] = st[sq[i] < 1 ? 1 : sq[i] > CM_PONE - 1 ? CM_PONE - 1 : sq[i]];
  }
};
static cm_tabs cm_make_tabs() {
  cm_tabs t;
  t.Init();
  return t;
}
