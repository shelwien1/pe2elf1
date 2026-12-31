// lv3.inc -- level 3, the one level of pjpg: the stock-shape families
// (IDX/l3, tc_fam: ten counters, three mixers and the final one, two APMs)
// and the value-shape families (IDX/l3v, jfam.inc's jv_fam), generated
// into MOD/l3: each family's constants and tables (_h.inc), its index
// builder and its configuration class C3_<family> or V3_<family> (_p.inc);
// and the level's class, which Model<f_DEC, Lv3> takes.
#include "MOD/l3/nz_h.inc"
#include "MOD/l3/nz_p.inc"
#include "MOD/l3/ne_h.inc"
#include "MOD/l3/ne_p.inc"
#include "MOD/l3/sd_h.inc"
#include "MOD/l3/sd_p.inc"
#include "MOD/l3/bin_h.inc"
#include "MOD/l3/bin_p.inc"
#include "MOD/l3/ctl_h.inc"
#include "MOD/l3/ctl_p.inc"

#include "MOD/l3/ac_h.inc"
#include "MOD/l3/ac_p.inc"
#include "MOD/l3/ed_h.inc"
#include "MOD/l3/ed_p.inc"
#include "MOD/l3/dc_h.inc"
#include "MOD/l3/dc_p.inc"
#include "MOD/l3/ls_h.inc"
#include "MOD/l3/ls_p.inc"
#include "MOD/l3/ah_h.inc"
#include "MOD/l3/ah_p.inc"
#include "MOD/l3/eh_h.inc"
#include "MOD/l3/eh_p.inc"
#include "MOD/l3/dh_h.inc"
#include "MOD/l3/dh_p.inc"

struct Lv3 {
  static const int id = 3;  // the archive header's level byte
#define LV_FAM(F) typedef C3_##F F;
  PJ_FAMS(LV_FAM)
#undef LV_FAM
#define LV_VFAM(F) typedef V3_##F F;
  PJ_VFAMS(LV_VFAM)
#undef LV_VFAM
};
