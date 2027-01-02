/*  The template IDX/idx2inc.pl reads alongside each .idx of IDX/l3v: a
    value family's index builder, its tables and its configuration class
    (jfam.inc's jv_fam, PLAN.md 7.3). Copied through into
    MOD/l3/<family>_p.inc with the family's name and prefix in place of
    their markers and `MakeIndex` by the statements that build the indices,
    and the Table() lines lifted out into the struct in
    MOD/l3/<family>_h.inc. Edit this file and the .idx, not MOD/;
    ../../mk.sh regenerates both.

    `_T0`-`_T7` or `_T15` are the counter tables, NT of them: the .idx's
    x0 to x7, or to x15 (16 cells a row, one per decision slot), `_Z` the distance counters (by z, the distance's bucket
    and the slot), `_G` the sign counters (by the sign prediction's bucket
    and the magnitude's closeness to the prediction).  The mixers, the final
    mixer and the APMs are jv_fam's own (jfam.inc).  */

void H3_ed_make( const H_ed_v & D, jvx & X ) {
  int x0, x1, x2, x3, x4, x5, x6, x7, m0, m1, m2, a0, a1, z;
  H_ed_VARS(H_LOCAL)

  x0 = 0;
  x0 = x0*14 + H3_ed_x0_ei[__min(13,__max(0,(ei)-(1-1)))];
  x0 = x0*12 + H3_ed_x0_ps[__min(30,__max(0,(ps)-(1-1)))];
  x0 = x0*2 + (((cls)>0+(1-1)));
  x0 = x0*3 + (((act)>3+(1-1))+((act)>8+(1-1)));
  x0 = x0*2 + (((left)>1+(1-1)));

  x1 = 0;
  x1 = x1*20 + H3_ed_x1_p2[__min(30,__max(0,(p2)-(1-1)))];
  x1 = x1*25 + H3_ed_x1_p1[__min(30,__max(0,(p1)-(1-1)))];
  x1 = x1*4 + H3_ed_x1_an[__min(17,__max(0,(an)-(1-1)))];
  x1 = x1*3 + (((nz)>0+(1-1))+((nz)>8+(1-1)));
  x1 = x1*2 + (((cnt)>6+(1-1)));

  x2 = 0;
  x2 = x2*14 + H3_ed_x2_ei[__min(13,__max(0,(ei)-(1-1)))];
  x2 = x2*2 + (((nz)>0+(1-1)));
  x2 = x2*6 + H3_ed_x2_left[__min(7,__max(0,(left)-(1-1)))];
  x2 = x2*6 + H3_ed_x2_lact[__min(14,__max(0,(lact)-(1-1)))];
  x2 = x2*4 + H3_ed_x2_inn[__min(7,__max(0,(inn)-(1-1)))];
  x2 = x2*4 + H3_ed_x2_e2d[__min(7,__max(0,(e2d)-(1-1)))];

  x3 = 0;
  x3 = x3*13 + H3_ed_x3_ei[__min(13,__max(0,(ei)-(1-1)))];
  x3 = x3*2 + (((cls)>0+(1-1)));

  x4 = 0;
  x4 = x4*9 + H3_ed_x4_lact[__min(15,__max(0,(lact)-(1-1)))];
  x4 = x4*18 + H3_ed_x4_xpx[__min(30,__max(0,(xpx)-(1-1)))];
  x4 = x4*20 + H3_ed_x4_xpbl[__min(30,__max(0,(xpbl)-(1-1)))];

  x5 = 0;
  x5 = x5*12 + H3_ed_x5_svn[__min(16,__max(0,(svn)-(1-1)))];
  x5 = x5*7 + H3_ed_x5_sin[__min(16,__max(0,(sin)-(1-1)))];
  x5 = x5*7 + H3_ed_x5_an[__min(17,__max(0,(an)-(1-1)))];
  x5 = x5*2 + (((nz)>0+(1-1)));
  x5 = x5*3 + (((cnt)>1+(1-1))+((cnt)>4+(1-1)));
  x5 = x5*3 + (((pn)>11+(1-1))+((pn)>15+(1-1)));

  x6 = 0;
  x6 = x6*5 + H3_ed_x6_e2d[__min(6,__max(0,(e2d)-(1-1)))];
  x6 = x6*17 + H3_ed_x6_r1[__min(31,__max(0,(r1)-(1-1)))];
  x6 = x6*9 + H3_ed_x6_r2[__min(31,__max(0,(r2)-(1-1)))];
  x6 = x6*3 + (((an)>1+(1-1))+((an)>3+(1-1)));
  x6 = x6*2 + (((left)>2+(1-1)));
  x6 = x6*2 + (((sin)>7+(1-1)));
  x6 = x6*2 + (((pbq)>63+(1-1)));

  x7 = 0;
  x7 = x7*13 + H3_ed_x7_ei[__min(13,__max(0,(ei)-(1-1)))];
  x7 = x7*10 + H3_ed_x7_act[__min(15,__max(0,(act)-(1-1)))];
  x7 = x7*2 + (((nz)>15+(1-1)));
  x7 = x7*6 + H3_ed_x7_lact[__min(14,__max(0,(lact)-(1-1)))];
  x7 = x7*4 + H3_ed_x7_inn[__min(7,__max(0,(inn)-(1-1)))];
  x7 = x7*4 + H3_ed_x7_left[__min(7,__max(0,(left)-(1-1)))];









  m0 = 0;
  m0 = m0*2 + (((tm)>0+(1-1)));
  m0 = m0*4 + H3_ed_m0_sur[__min(3,__max(0,(sur)-(1-1)))];

  m1 = 0;
  m1 = m1*2 + (((tm)>0+(1-1)));
  m1 = m1*11 + H3_ed_m1_ei[__min(13,__max(0,(ei)-(1-1)))];
  m1 = m1*2 + (((cls)>0+(1-1)));

  m2 = 0;
  m2 = m2*2 + (((tm)>0+(1-1)));
  m2 = m2*4 + H3_ed_m2_sur[__min(3,__max(0,(sur)-(1-1)))];
  m2 = m2*11 + H3_ed_m2_pbl[__min(30,__max(0,(pbl)-(1-1)))];

  a0 = 0;
  a0 = a0*4 + H3_ed_a0_sur[__min(3,__max(0,(sur)-(1-1)))];
  a0 = a0*12 + H3_ed_a0_pbl[__min(30,__max(0,(pbl)-(1-1)))];
  a0 = a0*2 + (((cls)>0+(1-1)));

  a1 = 0;
  a1 = a1*2 + (((sur)>1+(1-1)));
  a1 = a1*9 + H3_ed_a1_pbl[__min(30,__max(0,(pbl)-(1-1)))];
  a1 = a1*4 + H3_ed_a1_conf[__min(3,__max(0,(conf)-(1-1)))];

  z = 0;
  z = z*2 + (((conf)>6+(1-1)));
  X.c[0] = x0;  X.c[1] = x1;  X.c[2] = x2;  X.c[3] = x3;  X.c[4] = x4;  X.c[5] = x5;  X.c[6] = x6;  X.c[7] = x7;
  X.m[0] = m0;  X.m[1] = m1;  X.m[2] = m2;  X.s[0] = a0;  X.s[1] = a1;  X.z = z;
}


// the family's configuration class (jfam.inc's jv_fam reads it)
#define FC_CAT2(a, b) a##b
#define FC_CAT(a, b) FC_CAT2(a, b)
#define FCX(n) FC_CAT(H3_ed_, n)
#define FC_HASH(v, h) ((v) > (1LL << tc_hbits(h)) ? tc_hbits(h) : 0)
struct V3_ed {
  typedef H_ed_v V;
  typedef FCX(T) T;
  static const char* name() { return "ed"; }
  static INLINE void make(const V& D, jvx& X) { FCX(make)(D, X); }
  static void init(T* t) { t->FCX(Init)(); }
  static void quit(T* t) { t->FCX(Quit)(); }
  static u64 bytes(const T* t) { return t->FCX(Size); }
  // the counter tables (a multiple of 8)
  static constexpr int NT = 8;
  static INLINE u32* tab(T* t, int i) {
    u32* const p[NT] = {t->FCX(T0), t->FCX(T1), t->FCX(T2), t->FCX(T3), t->FCX(T4), t->FCX(T5),
                        t->FCX(T6), t->FCX(T7),
    };
    return p[i];
  }
  static INLINE u32* Z(T* t) { return t->FCX(Z); }
  static INLINE u32* G(T* t) { return t->FCX(G); }
  // a table's index: 0 direct, else hashed into 2^h rows
  static const int hc[NT];
  static const sz kc[NT];  // its rows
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
#define set const int V3_ed::
set hc[NT] = {
    FC_HASH(FCX(x0_Volume), FCX(h0)), FC_HASH(FCX(x1_Volume), FCX(h1)),
    FC_HASH(FCX(x2_Volume), FCX(h2)), FC_HASH(FCX(x3_Volume), FCX(h3)),
    FC_HASH(FCX(x4_Volume), FCX(h4)), FC_HASH(FCX(x5_Volume), FCX(h5)),
    FC_HASH(FCX(x6_Volume), FCX(h6)), FC_HASH(FCX(x7_Volume), FCX(h7)),
};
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
const sz V3_ed::kc[NT] = {
    tc_rows(FCX(x0_Volume), FCX(h0)), tc_rows(FCX(x1_Volume), FCX(h1)),
    tc_rows(FCX(x2_Volume), FCX(h2)), tc_rows(FCX(x3_Volume), FCX(h3)),
    tc_rows(FCX(x4_Volume), FCX(h4)), tc_rows(FCX(x5_Volume), FCX(h5)),
    tc_rows(FCX(x6_Volume), FCX(h6)), tc_rows(FCX(x7_Volume), FCX(h7)),
};
#undef FC_HASH
#undef FCX
#undef FC_CAT
#undef FC_CAT2
