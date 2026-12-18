/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l3v: a
    value family's index builder, its tables and its configuration class
    (jfam.inc's jv_fam, PLAN.md 7.3). Copied through into
    MOD/l3/<family>_p.inc with the family's name and prefix in place of
    their markers and `MakeIndex` by the statements that build the indices,
    and the Table() lines lifted out into the struct in
    MOD/l3/<family>_h.inc. Edit this file and the .idx, not MOD/;
    ../../mk.sh regenerates both.

    `_T0`-`_T15` are the sixteen counter tables (16 cells a row, one per
    decision slot), `_Z` the distance counters (by z, the distance's bucket
    and the slot), `_G` the sign counters (by the sign prediction's bucket
    and the magnitude's closeness to the prediction).  The mixers, the final
    mixer and the APMs are jv_fam's own (jfam.inc).  */

void H3_ah_make( const H_ah_v & D, jvx & X ) {
  int x0, x1, x2, x3, x4, x5, x6, x7, x8, x9, x10, x11, x12, x13, x14, x15, m0, m1, m2, a0, a1, z;
  H_ah_VARS(H_LOCAL)

  x0 = 0;
  x0 = x0*49 + H3_ah_x0_j[__min(48,__max(0,(j)-(1-1)))];
  x0 = x0*12 + H3_ah_x0_left[__min(27,__max(0,(left)-(1-1)))];
  x0 = x0*16 + H3_ah_x0_wavg[__min(15,__max(0,(wavg)-(1-1)))];
  x0 = x0*2 + (((cls)>0+(1-1)));

  x1 = 0;
  x1 = x1*49 + H3_ah_x1_j[__min(48,__max(0,(j)-(1-1)))];
  x1 = x1*16 + H3_ah_x1_c1[__min(15,__max(0,(c1)-(1-1)))];
  x1 = x1*16 + H3_ah_x1_c8[__min(15,__max(0,(c8)-(1-1)))];
  x1 = x1*8 + H3_ah_x1_left[__min(7,__max(0,(left)-(1-1)))];
  x1 = x1*2 + (((cls)>0+(1-1)));

  x2 = 0;
  x2 = x2*49 + H3_ah_x2_j[__min(48,__max(0,(j)-(1-1)))];
  x2 = x2*31 + H3_ah_x2_pls[__min(30,__max(0,(pls)-(1-1)))];
  x2 = x2*16 + H3_ah_x2_wavg[__min(15,__max(0,(wavg)-(1-1)))];
  x2 = x2*4 + H3_ah_x2_lsc[__min(3,__max(0,(lsc)-(1-1)))];
  x2 = x2*2 + (((cls)>0+(1-1)));

  x3 = 0;
  x3 = x3*49 + H3_ah_x3_j[__min(48,__max(0,(j)-(1-1)))];
  x3 = x3*50 + H3_ah_x3_nz[__min(49,__max(0,(nz)-(1-1)))];
  x3 = x3*32 + H3_ah_x3_nzd[__min(31,__max(0,(nzd)-(1-1)))];
  x3 = x3*2 + (((cls)>0+(1-1)));

  x4 = 0;
  x4 = x4*49 + H3_ah_x4_j[__min(48,__max(0,(j)-(1-1)))];
  x4 = x4*32 + H3_ah_x4_plr[__min(31,__max(0,(plr)-(1-1)))];
  x4 = x4*12 + H3_ah_x4_left[__min(27,__max(0,(left)-(1-1)))];
  x4 = x4*8 + H3_ah_x4_lsc[__min(7,__max(0,(lsc)-(1-1)))];
  x4 = x4*2 + (((cls)>0+(1-1)));

  x5 = 0;
  x5 = x5*49 + H3_ah_x5_j[__min(48,__max(0,(j)-(1-1)))];
  x5 = x5*16 + H3_ah_x5_act[__min(15,__max(0,(act)-(1-1)))];
  x5 = x5*12 + H3_ah_x5_left[__min(27,__max(0,(left)-(1-1)))];
  x5 = x5*2 + (((cls)>0+(1-1)));

  x6 = 0;
  x6 = x6*49 + H3_ah_x6_j[__min(48,__max(0,(j)-(1-1)))];
  x6 = x6*2 + (((cls)>0+(1-1)));
  x6 = x6*12 + H3_ah_x6_lrem[__min(11,__max(0,(lrem)-(1-1)))];
  x6 = x6*16 + H3_ah_x6_lrun[__min(15,__max(0,(lrun)-(1-1)))];
  x6 = x6*31 + H3_ah_x6_xpx[__min(30,__max(0,(xpx)-(1-1)))];
  x6 = x6*12 + H3_ah_x6_xleft[__min(27,__max(0,(xleft)-(1-1)))];

  x7 = 0;
  x7 = x7*49 + H3_ah_x7_j[__min(48,__max(0,(j)-(1-1)))];
  x7 = x7*16 + H3_ah_x7_run[__min(15,__max(0,(run)-(1-1)))];
  x7 = x7*12 + H3_ah_x7_left[__min(27,__max(0,(left)-(1-1)))];
  x7 = x7*2 + (((cls)>0+(1-1)));

  x8 = 0;
  x8 = x8*49 + H3_ah_x8_j[__min(48,__max(0,(j)-(1-1)))];
  x8 = x8*17 + H3_ah_x8_sa[__min(16,__max(0,(sa)-(1-1)))];
  x8 = x8*17 + H3_ah_x8_sl[__min(16,__max(0,(sl)-(1-1)))];
  x8 = x8*17 + H3_ah_x8_sal[__min(16,__max(0,(sal)-(1-1)))];
  x8 = x8*2 + (((cls)>0+(1-1)));

  x9 = 0;
  x9 = x9*49 + H3_ah_x9_j[__min(48,__max(0,(j)-(1-1)))];
  x9 = x9*17 + H3_ah_x9_s1[__min(16,__max(0,(s1)-(1-1)))];
  x9 = x9*17 + H3_ah_x9_s8[__min(16,__max(0,(s8)-(1-1)))];
  x9 = x9*17 + H3_ah_x9_s9[__min(16,__max(0,(s9)-(1-1)))];
  x9 = x9*2 + (((cls)>0+(1-1)));

  x10 = 0;
  x10 = x10*49 + H3_ah_x10_j[__min(48,__max(0,(j)-(1-1)))];
  x10 = x10*2 + (((cls)>0+(1-1)));

  x11 = 0;
  x11 = x11*49 + H3_ah_x11_j[__min(48,__max(0,(j)-(1-1)))];
  x11 = x11*2 + (((cls)>0+(1-1)));
  x11 = x11*8 + H3_ah_x11_lta[__min(7,__max(0,(lta)-(1-1)))];
  x11 = x11*8 + H3_ah_x11_ltl[__min(7,__max(0,(ltl)-(1-1)))];
  x11 = x11*12 + H3_ah_x11_lleft[__min(27,__max(0,(lleft)-(1-1)))];
  x11 = x11*31 + H3_ah_x11_xpc[__min(30,__max(0,(xpc)-(1-1)))];
  x11 = x11*31 + H3_ah_x11_xpr[__min(30,__max(0,(xpr)-(1-1)))];

  x12 = 0;
  x12 = x12*49 + H3_ah_x12_j[__min(48,__max(0,(j)-(1-1)))];
  x12 = x12*16 + H3_ah_x12_aa[__min(15,__max(0,(aa)-(1-1)))];
  x12 = x12*16 + H3_ah_x12_al[__min(15,__max(0,(al)-(1-1)))];
  x12 = x12*12 + H3_ah_x12_left[__min(27,__max(0,(left)-(1-1)))];
  x12 = x12*2 + (((cls)>0+(1-1)));

  x13 = 0;
  x13 = x13*49 + H3_ah_x13_j[__min(48,__max(0,(j)-(1-1)))];
  x13 = x13*17 + H3_ah_x13_pc[__min(16,__max(0,(pc)-(1-1)))];
  x13 = x13*16 + H3_ah_x13_lnz[__min(15,__max(0,(lnz)-(1-1)))];
  x13 = x13*16 + H3_ah_x13_run[__min(15,__max(0,(run)-(1-1)))];
  x13 = x13*2 + (((cls)>0+(1-1)));

  x14 = 0;
  x14 = x14*49 + H3_ah_x14_j[__min(48,__max(0,(j)-(1-1)))];
  x14 = x14*16 + H3_ah_x14_nb[__min(15,__max(0,(nb)-(1-1)))];
  x14 = x14*16 + H3_ah_x14_cc[__min(15,__max(0,(cc)-(1-1)))];
  x14 = x14*12 + H3_ah_x14_left[__min(27,__max(0,(left)-(1-1)))];
  x14 = x14*2 + (((cls)>0+(1-1)));

  x15 = 0;
  x15 = x15*49 + H3_ah_x15_j[__min(48,__max(0,(j)-(1-1)))];
  x15 = x15*31 + H3_ah_x15_pls[__min(30,__max(0,(pls)-(1-1)))];
  x15 = x15*12 + H3_ah_x15_left[__min(27,__max(0,(left)-(1-1)))];
  x15 = x15*8 + H3_ah_x15_lsc[__min(7,__max(0,(lsc)-(1-1)))];
  x15 = x15*2 + (((cls)>0+(1-1)));

  m0 = 0;
  m0 = m0*2 + (((cls)>0+(1-1)));

  m1 = 0;
  m1 = m1*49 + H3_ah_m1_j[__min(48,__max(0,(j)-(1-1)))];
  m1 = m1*2 + (((cls)>0+(1-1)));

  m2 = 0;
  m2 = m2*12 + H3_ah_m2_left[__min(27,__max(0,(left)-(1-1)))];
  m2 = m2*4 + H3_ah_m2_wavg[__min(3,__max(0,(wavg)-(1-1)))];

  a0 = 0;
  a0 = a0*49 + H3_ah_a0_j[__min(48,__max(0,(j)-(1-1)))];
  a0 = a0*2 + (((cls)>0+(1-1)));

  a1 = 0;
  a1 = a1*16 + H3_ah_a1_wavg[__min(15,__max(0,(wavg)-(1-1)))];
  a1 = a1*12 + H3_ah_a1_left[__min(27,__max(0,(left)-(1-1)))];

  z = 0;
  z = z*8 + H3_ah_z_kz[__min(7,__max(0,(kz)-(1-1)))];
  X.c[0] = x0;  X.c[1] = x1;  X.c[2] = x2;  X.c[3] = x3;  X.c[4] = x4;  X.c[5] = x5;  X.c[6] = x6;  X.c[7] = x7;
  X.c[8] = x8;  X.c[9] = x9;  X.c[10] = x10;  X.c[11] = x11;  X.c[12] = x12;  X.c[13] = x13;  X.c[14] = x14;  X.c[15] = x15;
  X.m[0] = m0;  X.m[1] = m1;  X.m[2] = m2;  X.s[0] = a0;  X.s[1] = a1;  X.z = z;
}


// the family's configuration class (jfam.inc's jv_fam reads it)
#define FC_CAT2(a, b) a##b
#define FC_CAT(a, b) FC_CAT2(a, b)
#define FCX(n) FC_CAT(H3_ah_, n)
#define FC_HASH(v, h) ((v) > (1LL << tc_hbits(h)) ? tc_hbits(h) : 0)
struct V3_ah {
  typedef H_ah_v V;
  typedef FCX(T) T;
  static const char* name() { return "ah"; }
  static INLINE void make(const V& D, jvx& X) { FCX(make)(D, X); }
  static void init(T* t) { t->FCX(Init)(); }
  static void quit(T* t) { t->FCX(Quit)(); }
  static u64 bytes(const T* t) { return t->FCX(Size); }
  static INLINE u32* tab(T* t, int i) {
    u32* const p[16] = {t->FCX(T0), t->FCX(T1), t->FCX(T2), t->FCX(T3), t->FCX(T4), t->FCX(T5),
                        t->FCX(T6), t->FCX(T7), t->FCX(T8), t->FCX(T9), t->FCX(T10), t->FCX(T11),
                        t->FCX(T12), t->FCX(T13), t->FCX(T14), t->FCX(T15)};
    return p[i];
  }
  static INLINE u32* Z(T* t) { return t->FCX(Z); }
  static INLINE u32* G(T* t) { return t->FCX(G); }
  // a table's index: 0 direct, else hashed into 2^h rows
  static const int hc[16];
  static const sz kc[16];  // its rows
  // the mixers' and APMs' rows
  static const int kM0, kM1, kM2, kS0, kS1, kZ;
  // the counters' limits, the parametric scale, the mixers' rates (first
  // layer, its boost at the start, the final one)
  static const int lim, limz, psn, lr, lrb, lrf;
  static const int lrp, lrfp;  // lr and lrf of a primed start (0 in the .idx: lr, lrf)
  // by the decision's slot (version 71), at a zero (z), the sign (s), an
  // exponent bit (e) and a mantissa bit (m): the mixers' rates, the first
  // ones' and the final one's in 16ths of lr and lrf; the APMs' rate; the
  // output's weights of the final mixer and the first two APMs, in 16ths
  // (the third APM's 16 less theirs)
  static const int lkz, lks, lke, lkm, fkz, fks, fke, fkm;
  static const int arz, ars, are, arm, bz0, bz1, bz2, bs0, bs1, bs2, be0, be1, be2, bm0, bm1, bm2;
};
#define set const int V3_ah::
set hc[16] = {
    FC_HASH(FCX(x0_Volume), FCX(h0)),   FC_HASH(FCX(x1_Volume), FCX(h1)),   FC_HASH(FCX(x2_Volume), FCX(h2)),
    FC_HASH(FCX(x3_Volume), FCX(h3)),   FC_HASH(FCX(x4_Volume), FCX(h4)),   FC_HASH(FCX(x5_Volume), FCX(h5)),
    FC_HASH(FCX(x6_Volume), FCX(h6)),   FC_HASH(FCX(x7_Volume), FCX(h7)),   FC_HASH(FCX(x8_Volume), FCX(h8)),
    FC_HASH(FCX(x9_Volume), FCX(h9)),   FC_HASH(FCX(x10_Volume), FCX(h10)), FC_HASH(FCX(x11_Volume), FCX(h11)),
    FC_HASH(FCX(x12_Volume), FCX(h12)), FC_HASH(FCX(x13_Volume), FCX(h13)), FC_HASH(FCX(x14_Volume), FCX(h14)),
    FC_HASH(FCX(x15_Volume), FCX(h15))};
set kM0 = (int)FCX(m0_Volume);
set kM1 = (int)FCX(m1_Volume);
set kM2 = (int)FCX(m2_Volume);
set kS0 = (int)FCX(a0_Volume);
set kS1 = (int)FCX(a1_Volume);
set kZ = (int)FCX(z_Volume);
set lim = tc_clamp(FCX(lim), 1, 1023);
set limz = tc_clamp(FCX(limz), 1, 1023);
set psn = tc_clamp(FCX(psn), 1, 255);
set lr = tc_clamp(FCX(lr), 1, 4095);
set lrb = tc_clamp(FCX(lrb), 0, 8191);
set lrf = tc_clamp(FCX(lrf), 1, 4095);
set lrp = FCX(lrp) ? tc_clamp(FCX(lrp), 1, 4095) : tc_clamp(FCX(lr), 1, 4095);
set lrfp = FCX(lrfp) ? tc_clamp(FCX(lrfp), 1, 4095) : tc_clamp(FCX(lrf), 1, 4095);
set arz = tc_clamp(FCX(arz), 1, 15);
set ars = tc_clamp(FCX(ars), 1, 15);
set are = tc_clamp(FCX(are), 1, 15);
set arm = tc_clamp(FCX(arm), 1, 15);
set bz0 = tc_clamp(FCX(bz0), 0, 16);
set bz1 = tc_clamp(FCX(bz1), 0, 16);
set bz2 = tc_clamp(FCX(bz2), 0, 16);
set bs0 = tc_clamp(FCX(bs0), 0, 16);
set bs1 = tc_clamp(FCX(bs1), 0, 16);
set bs2 = tc_clamp(FCX(bs2), 0, 16);
set be0 = tc_clamp(FCX(be0), 0, 16);
set be1 = tc_clamp(FCX(be1), 0, 16);
set be2 = tc_clamp(FCX(be2), 0, 16);
set bm0 = tc_clamp(FCX(bm0), 0, 16);
set bm1 = tc_clamp(FCX(bm1), 0, 16);
set bm2 = tc_clamp(FCX(bm2), 0, 16);
set lkz = tc_clamp(FCX(lkz), 0, 63);
set lks = tc_clamp(FCX(lks), 0, 63);
set lke = tc_clamp(FCX(lke), 0, 63);
set lkm = tc_clamp(FCX(lkm), 0, 63);
set fkz = tc_clamp(FCX(fkz), 0, 63);
set fks = tc_clamp(FCX(fks), 0, 63);
set fke = tc_clamp(FCX(fke), 0, 63);
set fkm = tc_clamp(FCX(fkm), 0, 63);
#undef set
const sz V3_ah::kc[16] = {
    tc_rows(FCX(x0_Volume), FCX(h0)),   tc_rows(FCX(x1_Volume), FCX(h1)),   tc_rows(FCX(x2_Volume), FCX(h2)),
    tc_rows(FCX(x3_Volume), FCX(h3)),   tc_rows(FCX(x4_Volume), FCX(h4)),   tc_rows(FCX(x5_Volume), FCX(h5)),
    tc_rows(FCX(x6_Volume), FCX(h6)),   tc_rows(FCX(x7_Volume), FCX(h7)),   tc_rows(FCX(x8_Volume), FCX(h8)),
    tc_rows(FCX(x9_Volume), FCX(h9)),   tc_rows(FCX(x10_Volume), FCX(h10)), tc_rows(FCX(x11_Volume), FCX(h11)),
    tc_rows(FCX(x12_Volume), FCX(h12)), tc_rows(FCX(x13_Volume), FCX(h13)), tc_rows(FCX(x14_Volume), FCX(h14)),
    tc_rows(FCX(x15_Volume), FCX(h15))};
#undef FC_HASH
#undef FCX
#undef FC_CAT
#undef FC_CAT2
