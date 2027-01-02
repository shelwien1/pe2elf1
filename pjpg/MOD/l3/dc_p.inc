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

void H3_dc_make( const H_dc_v & D, jvx & X ) {
  int x0, x1, x2, x3, x4, x5, x6, x7, m0, m1, m2, a0, a1, z;
  H_dc_VARS(H_LOCAL)

  x0 = 0;
  x0 = x0*12 + H3_dc_x0_gla[__min(15,__max(0,(gla)-(1-1)))];
  x0 = x0*3 + (((sra)>7+(1-1))+((sra)>8+(1-1)));
  x0 = x0*3 + (((srl)>7+(1-1))+((srl)>8+(1-1)));
  x0 = x0*2 + (((xlact)>0+(1-1)));
  x0 = x0*2 + (((aal)>6+(1-1)));
  x0 = x0*3 + (((d4)>15+(1-1))+((d4)>16+(1-1)));
  x0 = x0*2 + (((nze)>0+(1-1)));

  x1 = 0;
  x1 = x1*10 + H3_dc_x1_gd2[__min(15,__max(0,(gd2)-(1-1)))];
  x1 = x1*4 + H3_dc_x1_act[__min(15,__max(0,(act)-(1-1)))];
  x1 = x1*5 + H3_dc_x1_spread[__min(15,__max(0,(spread)-(1-1)))];
  x1 = x1*2 + (((d3)>15+(1-1)));
  x1 = x1*2 + (((d2)>15+(1-1)));
  x1 = x1*2 + (((d4)>16+(1-1)));
  x1 = x1*3 + (((aal)>0+(1-1))+((aal)>3+(1-1)));

  x2 = 0;
  x2 = x2*12 + H3_dc_x2_d4[__min(31,__max(0,(d4)-(1-1)))];
  x2 = x2*4 + H3_dc_x2_conf[__min(15,__max(0,(conf)-(1-1)))];
  x2 = x2*2 + (((cls)>0+(1-1)));
  x2 = x2*3 + (((nz)>0+(1-1))+((nz)>5+(1-1)));
  x2 = x2*2 + (((act)>10+(1-1)));
  x2 = x2*3 + (((xlact)>4+(1-1))+((xlact)>10+(1-1)));

  x3 = 0;
  x3 = x3*9 + H3_dc_x3_d2[__min(31,__max(0,(d2)-(1-1)))];
  x3 = x3*9 + H3_dc_x3_d3[__min(31,__max(0,(d3)-(1-1)))];
  x3 = x3*3 + (((d0)>11+(1-1))+((d0)>19+(1-1)));
  x3 = x3*5 + H3_dc_x3_d1[__min(21,__max(0,(d1)-(1-1)))];
  x3 = x3*2 + (((nz)>0+(1-1)));

  x4 = 0;
  x4 = x4*7 + H3_dc_x4_d0[__min(31,__max(0,(d0)-(1-1)))];
  x4 = x4*9 + H3_dc_x4_d1[__min(31,__max(0,(d1)-(1-1)))];
  x4 = x4*2 + (((act)>0+(1-1)));
  x4 = x4*2 + (((aal)>0+(1-1)));
  x4 = x4*5 + H3_dc_x4_d3[__min(20,__max(0,(d3)-(1-1)))];
  x4 = x4*2 + (((xlact)>0+(1-1)));

  x5 = 0;
  x5 = x5*11 + H3_dc_x5_gd2[__min(15,__max(0,(gd2)-(1-1)))];
  x5 = x5*5 + H3_dc_x5_aal[__min(15,__max(0,(aal)-(1-1)))];
  x5 = x5*3 + (((conf)>11+(1-1))+((conf)>14+(1-1)));
  x5 = x5*2 + (((cls)>0+(1-1)));
  x5 = x5*4 + H3_dc_x5_d3[__min(20,__max(0,(d3)-(1-1)))];
  x5 = x5*2 + (((nze)>0+(1-1)));

  x6 = 0;
  x6 = x6*4 + H3_dc_x6_spread[__min(15,__max(0,(spread)-(1-1)))];
  x6 = x6*10 + H3_dc_x6_d2[__min(21,__max(0,(d2)-(1-1)))];
  x6 = x6*2 + (((gl2)>7+(1-1)));
  x6 = x6*2 + (((gla)>0+(1-1)));
  x6 = x6*8 + H3_dc_x6_d0[__min(22,__max(0,(d0)-(1-1)))];

  x7 = 0;
  x7 = x7*8 + H3_dc_x7_spread[__min(15,__max(0,(spread)-(1-1)))];
  x7 = x7*3 + (((conf)>11+(1-1))+((conf)>13+(1-1)));
  x7 = x7*2 + (((act)>0+(1-1)));









  m0 = 0;
  m0 = m0*2 + (((tm)>0+(1-1)));
  m0 = m0*4 + H3_dc_m0_sur[__min(3,__max(0,(sur)-(1-1)))];

  m1 = 0;
  m1 = m1*2 + (((tm)>0+(1-1)));
  m1 = m1*16 + H3_dc_m1_gla[__min(15,__max(0,(gla)-(1-1)))];

  m2 = 0;
  m2 = m2*2 + (((tm)>0+(1-1)));
  m2 = m2*10 + H3_dc_m2_spread[__min(15,__max(0,(spread)-(1-1)))];

  a0 = 0;
  a0 = a0*2 + (((cls)>0+(1-1)));
  a0 = a0*8 + H3_dc_a0_conf[__min(15,__max(0,(conf)-(1-1)))];

  a1 = 0;
  a1 = a1*4 + H3_dc_a1_sur[__min(3,__max(0,(sur)-(1-1)))];
  a1 = a1*4 + H3_dc_a1_ctxr[__min(15,__max(0,(ctxr)-(1-1)))];
  a1 = a1*2 + (((cls)>0+(1-1)));

  z = 0;
  X.c[0] = x0;  X.c[1] = x1;  X.c[2] = x2;  X.c[3] = x3;  X.c[4] = x4;  X.c[5] = x5;  X.c[6] = x6;  X.c[7] = x7;
  X.m[0] = m0;  X.m[1] = m1;  X.m[2] = m2;  X.s[0] = a0;  X.s[1] = a1;  X.z = z;
}


// the family's configuration class (jfam.inc's jv_fam reads it)
#define FC_CAT2(a, b) a##b
#define FC_CAT(a, b) FC_CAT2(a, b)
#define FCX(n) FC_CAT(H3_dc_, n)
#define FC_HASH(v, h) ((v) > (1LL << tc_hbits(h)) ? tc_hbits(h) : 0)
struct V3_dc {
  typedef H_dc_v V;
  typedef FCX(T) T;
  static const char* name() { return "dc"; }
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
#define set const int V3_dc::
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
const sz V3_dc::kc[NT] = {
    tc_rows(FCX(x0_Volume), FCX(h0)), tc_rows(FCX(x1_Volume), FCX(h1)),
    tc_rows(FCX(x2_Volume), FCX(h2)), tc_rows(FCX(x3_Volume), FCX(h3)),
    tc_rows(FCX(x4_Volume), FCX(h4)), tc_rows(FCX(x5_Volume), FCX(h5)),
    tc_rows(FCX(x6_Volume), FCX(h6)), tc_rows(FCX(x7_Volume), FCX(h7)),
};
#undef FC_HASH
#undef FCX
#undef FC_CAT
#undef FC_CAT2
