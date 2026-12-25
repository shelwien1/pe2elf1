// Made by IDX/idx2inc.pl of IDX/cm2.idx and cm2.inc: change those, and run ./mk.sh mod.
//
// Rows of the second model's tables: widths, probabilities, and weights of the mixer.

// (for each question one: is it as predicted, to which side, further, still further)

// Where the mixer's rows of each question start: in its three sets one after another, its
// second layer, and what is made of its result
static const uint
  C2_ZA_AT = 0,
  C2_ZB_AT = C2_ZA_AT+uint(C2_za_Volume),
  C2_ZC_AT = C2_ZB_AT+uint(C2_zb_Volume),
  C2_SA_AT = C2_ZC_AT+uint(C2_zc_Volume),
  C2_SB_AT = C2_SA_AT+uint(C2_sa_Volume),
  C2_SC_AT = C2_SB_AT+uint(C2_sb_Volume),
  C2_FA_AT = C2_SC_AT+uint(C2_sc_Volume),
  C2_FB_AT = C2_FA_AT+uint(C2_fa_Volume),
  C2_FC_AT = C2_FB_AT+uint(C2_fb_Volume),
  C2_MA_AT = C2_FC_AT+uint(C2_fc_Volume),
  C2_MB_AT = C2_MA_AT+uint(C2_ma_Volume),
  C2_MC_AT = C2_MB_AT+uint(C2_mb_Volume),
  C2_SETS = C2_MC_AT+uint(C2_mc_Volume),
  C2_ZD_AT = 0,
  C2_SD_AT = C2_ZD_AT+uint(C2_zd_Volume),
  C2_FD_AT = C2_SD_AT+uint(C2_sd_Volume),
  C2_MD_AT = C2_FD_AT+uint(C2_fd_Volume),
  C2_FINS = C2_MD_AT+uint(C2_md_Volume),
  C2_ZE_AT = 0,
  C2_SE_AT = C2_ZE_AT+uint(C2_ze_Volume),
  C2_FE_AT = C2_SE_AT+uint(C2_se_Volume),
  C2_ME_AT = C2_FE_AT+uint(C2_fe_Volume),
  C2_MAPS = C2_ME_AT+uint(C2_me_Volume);

static void C2_fill( C2_T& T ) {
  #define F(N,n) clear( T.C2_##N, C2_##n##_Volume )
  #define F4(N,n) clear( T.C2_##N, C2_##n##_Volume*4 )
  F(W0,w0); F(W1,w1); F(W2,w2); F(V0,v0); F(V1,v1); F(V2,v2);
  F4(A1,a1); F4(A4Y,a4y); F4(A4Z,a4z); F4(A4N,a4n); F4(A5Y,a5y); F4(A5N,a5n); F4(A6,a6); F4(A7,a7); F4(D4,d4); F4(D5,d5);
  F4(D6,d6); F4(D7,d7);
  F(Z0,z0); F(Z1,z1); F(Z2,z2); F(Z3,z3); F(S0,s0); F(S1,s1); F(S2,s2); F(S3,s3); F(F0,f0); F(F1,f1);
  F(F2,f2); F(F3,f3); F(F4,f4); F(F5,f5); F(F6,f6); F(F7,f7); F(M0,m0); F(M1,m1); F(M2,m2); F(M3,m3);
  F(M4,m4); F(M5,m5); F(M6,m6); F(M7,m7);
  #undef F
  #undef F4
}

static INLINE void C2_widths( C2_T& T, Width** w, int ci, int k, int bd, int ba, int bg, int bo, int bp, int n, int some, int run, int nr ) {
  int w0,w1,w2;

  w0 = 0;
  w0 = w0*2 + (((ci)>0+(1-1)));
  w0 = w0*13 + C2_w0_bd[__min(12,__max(0,(bd)-(1-1)))];
  w0 = w0*16 + C2_w0_ba[__min(30,__max(0,(ba)-(1-1)))];
  w0 = w0*16 + C2_w0_bg[__min(30,__max(0,(bg)-(1-1)))];

  w1 = 0;
  w1 = w1*2 + (((ci)>0+(1-1)));
  w1 = w1*13 + C2_w1_bd[__min(12,__max(0,(bd)-(1-1)))];
  w1 = w1*16 + C2_w1_ba[__min(30,__max(0,(ba)-(1-1)))];
  w1 = w1*16 + C2_w1_bo[__min(30,__max(0,(bo)-(1-1)))];

  w2 = 0;
  w2 = w2*2 + (((ci)>0+(1-1)));
  w2 = w2*13 + C2_w2_bd[__min(12,__max(0,(bd)-(1-1)))];
  w2 = w2*16 + C2_w2_ba[__min(30,__max(0,(ba)-(1-1)))];
  w2 = w2*16 + C2_w2_bg[__min(30,__max(0,(bg)-(1-1)))];
  w[0] = T.C2_W0+w0; w[1] = T.C2_W1+w1; w[2] = T.C2_W2+w2;
}
static INLINE void C2_widths_dc( C2_T& T, Width** w, int ci, int sp, int ba, int bg ) {
  int v0,v1,v2;

  v0 = 0;
  v0 = v0*2 + (((ci)>0+(1-1)));
  v0 = v0*32 + C2_v0_sp[__min(31,__max(0,(sp)-(1-1)))];
  v0 = v0*16 + C2_v0_bg[__min(30,__max(0,(bg)-(1-1)))];

  v1 = 0;
  v1 = v1*2 + (((ci)>0+(1-1)));

  v2 = 0;
  v2 = v2*2 + (((ci)>0+(1-1)));
  v2 = v2*16 + C2_v2_ba[__min(30,__max(0,(ba)-(1-1)))];
  v2 = v2*16 + C2_v2_bg[__min(30,__max(0,(bg)-(1-1)))];
  w[0] = T.C2_V0+v0; w[1] = T.C2_V1+v1; w[2] = T.C2_V2+v2;
}
static INLINE void C2_ac( C2_T& T, Prob** c, int ci, int k, int bd, int ba, int bg, int bo, int bp, int n, int some, int run, int nr, int nl, int nu ) {
  int a1,a6,a7;

  a1 = 0;
  a1 = a1*2 + (((ci)>0+(1-1)));
  a1 = (a1<<6) + (((k)&63)); // 111111
  a1 = a1*8 + C2_a1_some[__min(15,__max(0,(some)-(1-1)))];
  a1 = a1*16 + C2_a1_bg[__min(30,__max(0,(bg)-(1-1)))];

  a6 = 0;
  a6 = a6*2 + (((ci)>0+(1-1)));
  a6 = (a6<<6) + (((n)&63)); // 111111
  a6 = a6*16 + C2_a6_run[__min(23,__max(0,(run)-(1-1)))];
  a6 = a6*8 + C2_a6_nr[__min(24,__max(0,(nr)-(1-1)))];

  a7 = 0;
  a7 = a7*2 + (((ci)>0+(1-1)));
  a7 = (a7<<6) + (((k)&63)); // 111111
  a7 = a7*8 + C2_a7_nr[__min(24,__max(0,(nr)-(1-1)))];
  a7 = a7*4 + C2_a7_nl[__min(7,__max(0,(nl)-(1-1)))];
  a7 = a7*4 + C2_a7_nu[__min(7,__max(0,(nu)-(1-1)))];
  c[1] = T.C2_A1+a1*4; c[6] = T.C2_A6+a6*4; c[7] = T.C2_A7+a7*4;
}
static INLINE void C2_ac_y( C2_T& T, Prob** c, int ci, int k, int bd, int ba, int bg, int bo, int bp, int n, int some, int run, int nr, bool two, int sy, int sc, int sb ) {
  int a4y,a4z,a5y;
  if( two ) {

    a4z = 0;
    a4z = (a4z<<6) + (((k)&63)); // 111111
    a4z = a4z*15 + C2_a4z_sy[__min(30,__max(0,(sy)-(1-1)))];
    a4z = a4z*7 + C2_a4z_sc[__min(30,__max(0,(sc)-(1-1)))];
    c[4] = T.C2_A4Z+a4z*4;
  } else {

    a4y = 0;
    a4y = a4y*2 + (((ci)>0+(1-1)));
    a4y = (a4y<<6) + (((k)&63)); // 111111
    a4y = a4y*15 + C2_a4y_sy[__min(30,__max(0,(sy)-(1-1)))];
    a4y = a4y*8 + C2_a4y_some[__min(15,__max(0,(some)-(1-1)))];
    c[4] = T.C2_A4Y+a4y*4;
  }

  a5y = 0;
  a5y = (a5y<<6) + (((k)&63)); // 111111
  a5y = a5y*15 + C2_a5y_sb[__min(30,__max(0,(sb)-(1-1)))];
  a5y = a5y*7 + C2_a5y_sy[__min(30,__max(0,(sy)-(1-1)))];
  c[5] = T.C2_A5Y+a5y*4;
}
static INLINE void C2_ac_n( C2_T& T, Prob** c, int ci, int k, int bd, int ba, int bg, int bo, int bp, int n, int some, int run, int nr, int n1, int n8, int n9, int nl, int nu ) {
  int a4n,a5n;

  a4n = 0;
  a4n = a4n*2 + (((ci)>0+(1-1)));
  a4n = (a4n<<6) + (((k)&63)); // 111111
  a4n = a4n*32 + C2_a4n_bg[__min(31,__max(0,(bg)-(1-1)))];

  a5n = 0;
  a5n = a5n*2 + (((ci)>0+(1-1)));
  a5n = (a5n<<6) + (((k)&63)); // 111111
  a5n = a5n*4 + C2_a5n_n1[__min(7,__max(0,(n1)-(1-1)))];
  a5n = a5n*4 + C2_a5n_n8[__min(7,__max(0,(n8)-(1-1)))];
  a5n = a5n*4 + C2_a5n_n9[__min(7,__max(0,(n9)-(1-1)))];
  c[4] = T.C2_A4N+a4n*4; c[5] = T.C2_A5N+a5n*4;
}
static INLINE void C2_dc( C2_T& T, Prob** c, int ci, int ba, int bg, int bo, int bp, int sp, int m, const uint* e, const uint* t ) {
  const int e0=e[0], e1=e[1], e2=e[2], e3=e[3], t0=t[0], t1=t[1], t2=t[2], t3=t[3]; int d4,d5,d6,d7;

  d4 = 0;
  d4 = d4*2 + (((ci)>0+(1-1)));
  d4 = d4*15 + C2_d4_e0[__min(14,__max(0,(e0)-(1-1)))];
  d4 = d4*15 + C2_d4_e1[__min(14,__max(0,(e1)-(1-1)))];
  d4 = d4*8 + C2_d4_sp[__min(31,__max(0,(sp)-(1-1)))];

  d5 = 0;
  d5 = d5*2 + (((ci)>0+(1-1)));
  d5 = d5*15 + C2_d5_e2[__min(14,__max(0,(e2)-(1-1)))];
  d5 = d5*15 + C2_d5_e3[__min(14,__max(0,(e3)-(1-1)))];
  d5 = d5*8 + C2_d5_m[__min(7,__max(0,(m)-(1-1)))];

  d6 = 0;
  d6 = d6*2 + (((ci)>0+(1-1)));
  d6 = d6*8 + C2_d6_m[__min(7,__max(0,(m)-(1-1)))];
  d6 = d6*32 + C2_d6_sp[__min(31,__max(0,(sp)-(1-1)))];

  d7 = 0;
  d7 = d7*2 + (((ci)>0+(1-1)));
  d7 = d7*3 + (((t0)>0+(1-1))+((t0)>1+(1-1)));
  d7 = d7*3 + (((t1)>0+(1-1))+((t1)>1+(1-1)));
  d7 = d7*3 + (((t2)>0+(1-1))+((t2)>1+(1-1)));
  d7 = d7*3 + (((t3)>0+(1-1))+((t3)>1+(1-1)));
  d7 = d7*16 + C2_d7_ba[__min(30,__max(0,(ba)-(1-1)))];
  c[4] = T.C2_D4+d4*4; c[5] = T.C2_D5+d5*4; c[6] = T.C2_D6+d6*4; c[7] = T.C2_D7+d7*4;
}
static INLINE void C2_zero( C2_T& T, Prob** c, uint* m, int ci, int k, int bd, int ba, int bg, int bo, int bp, int xx, int dq, int sure, int r ) {
  int z0,z1,z2,z3,za,zb,zc,zd,ze;

  z0 = 0;
  z0 = z0*2 + (((ci)>0+(1-1)));
  z0 = (z0<<6) + (((k)&63)); // 111111
  z0 = z0*24 + C2_z0_xx[__min(23,__max(0,(xx)-(1-1)))];

  z1 = 0;
  z1 = z1*2 + (((ci)>0+(1-1)));
  z1 = z1*8 + C2_z1_dq[__min(12,__max(0,(dq)-(1-1)))];
  z1 = z1*16 + C2_z1_sure[__min(15,__max(0,(sure)-(1-1)))];

  z2 = 0;
  z2 = z2*2 + (((ci)>0+(1-1)));
  z2 = z2*16 + C2_z2_ba[__min(30,__max(0,(ba)-(1-1)))];
  z2 = z2*16 + C2_z2_bg[__min(30,__max(0,(bg)-(1-1)))];
  z2 = z2*2 + (((r)>0+(1-1)));

  z3 = 0;
  z3 = z3*2 + (((ci)>0+(1-1)));
  z3 = z3*16 + C2_z3_bp[__min(30,__max(0,(bp)-(1-1)))];
  z3 = z3*16 + C2_z3_ba[__min(30,__max(0,(ba)-(1-1)))];
  z3 = z3*13 + C2_z3_bd[__min(12,__max(0,(bd)-(1-1)))];

  za = 0;
  za = za*2 + (((ci)>0+(1-1)));
  za = za*13 + C2_za_bd[__min(12,__max(0,(bd)-(1-1)))];

  zb = 0;
  zb = zb*16 + C2_zb_sure[__min(15,__max(0,(sure)-(1-1)))];
  zb = zb*8 + C2_zb_dq[__min(12,__max(0,(dq)-(1-1)))];

  zc = 0;
  zc = zc*2 + (((ci)>0+(1-1)));
  zc = (zc<<6) + (((k)&63)); // 111111

  zd = 0;
  zd = zd*2 + (((ci)>0+(1-1)));
  zd = zd*2 + (((k)>0+(1-1)));

  ze = 0;
  ze = ze*2 + (((ci)>0+(1-1)));
  ze = ze*13 + C2_ze_bd[__min(12,__max(0,(bd)-(1-1)))];
  ze = ze*8 + C2_ze_dq[__min(12,__max(0,(dq)-(1-1)))];
  c[0] = T.C2_Z0+z0; if( k==0 ) c[1] = T.C2_Z1+z1; c[2] = T.C2_Z2+z2; c[3] = T.C2_Z3+z3;
  m[0] = C2_ZA_AT+uint(za); m[1] = C2_ZB_AT+uint(zb); m[2] = C2_ZC_AT+uint(zc); m[3] = C2_ZD_AT+uint(zd); m[4] = C2_ZE_AT+uint(ze);
}
static INLINE void C2_side( C2_T& T, Prob** c, uint* m, int ci, int k, int bd, int ba, int bg, int bo, int bp, int xx, int x3, int sure, int r, int sg ) {
  int s0,s1,s2,s3,sa,sb,sc,sd,se;

  s0 = 0;
  s0 = s0*2 + (((ci)>0+(1-1)));
  s0 = (s0<<6) + (((k)&63)); // 111111
  s0 = s0*24 + C2_s0_xx[__min(23,__max(0,(xx)-(1-1)))];

  s1 = 0;
  s1 = s1*16 + C2_s1_x3[__min(30,__max(0,(x3)-(1-1)))];
  s1 = s1*16 + C2_s1_sure[__min(15,__max(0,(sure)-(1-1)))];

  s2 = 0;
  s2 = s2*2 + (((ci)>0+(1-1)));
  s2 = s2*13 + C2_s2_bd[__min(12,__max(0,(bd)-(1-1)))];
  s2 = s2*3 + (((sg)>0+(1-1))+((sg)>1+(1-1)));

  s3 = 0;
  s3 = s3*16 + C2_s3_ba[__min(30,__max(0,(ba)-(1-1)))];
  s3 = s3*24 + C2_s3_xx[__min(23,__max(0,(xx)-(1-1)))];

  sa = 0;
  sa = sa*2 + (((ci)>0+(1-1)));
  sa = sa*3 + (((sg)>0+(1-1))+((sg)>1+(1-1)));

  sb = 0;
  sb = sb*16 + C2_sb_x3[__min(30,__max(0,(x3)-(1-1)))];
  sb = sb*16 + C2_sb_sure[__min(15,__max(0,(sure)-(1-1)))];

  sc = 0;
  sc = sc*24 + C2_sc_xx[__min(23,__max(0,(xx)-(1-1)))];

  sd = 0;
  sd = sd*3 + (((sg)>0+(1-1))+((sg)>1+(1-1)));

  se = 0;
  se = se*2 + (((ci)>0+(1-1)));
  se = se*3 + (((sg)>0+(1-1))+((sg)>1+(1-1)));
  se = se*16 + C2_se_sure[__min(15,__max(0,(sure)-(1-1)))];
  c[0] = T.C2_S0+s0; if( k==0 ) c[1] = T.C2_S1+s1; c[2] = T.C2_S2+s2; c[3] = T.C2_S3+s3;
  m[0] = C2_SA_AT+uint(sa); m[1] = C2_SB_AT+uint(sb); m[2] = C2_SC_AT+uint(sc); m[3] = C2_SD_AT+uint(sd); m[4] = C2_SE_AT+uint(se);
}
static INLINE void C2_far( C2_T& T, Prob** c, uint* m, int ci, int k, int bd, int ba, int bg, int bo, int bp, int xu, int sure, int r, int sg, int up, int z ) {
  int f0,f1,f2,f3,f4,f5,f6,f7,fa,fb,fc,fd,fe;

  f0 = 0;
  f0 = f0*16 + C2_f0_z[__min(15,__max(0,(z)-(1-1)))];
  f0 = f0*2 + (((ci)>0+(1-1)));
  f0 = (f0<<6) + (((k)&63)); // 111111

  f1 = 0;
  f1 = f1*16 + C2_f1_z[__min(15,__max(0,(z)-(1-1)))];
  f1 = f1*16 + C2_f1_ba[__min(30,__max(0,(ba)-(1-1)))];
  f1 = f1*16 + C2_f1_bg[__min(30,__max(0,(bg)-(1-1)))];

  f2 = 0;
  f2 = f2*16 + C2_f2_z[__min(15,__max(0,(z)-(1-1)))];
  f2 = f2*16 + C2_f2_bp[__min(30,__max(0,(bp)-(1-1)))];
  f2 = f2*2 + (((ci)>0+(1-1)));
  f2 = f2*24 + C2_f2_xu[__min(23,__max(0,(xu)-(1-1)))];

  f3 = 0;
  f3 = f3*16 + C2_f3_z[__min(15,__max(0,(z)-(1-1)))];
  f3 = f3*2 + (((ci)>0+(1-1)));
  f3 = f3*16 + C2_f3_ba[__min(30,__max(0,(ba)-(1-1)))];
  f3 = f3*16 + C2_f3_bo[__min(30,__max(0,(bo)-(1-1)))];

  f4 = 0;
  f4 = f4*16 + C2_f4_z[__min(15,__max(0,(z)-(1-1)))];

  f5 = 0;
  f5 = f5*16 + C2_f5_z[__min(15,__max(0,(z)-(1-1)))];

  f6 = 0;
  f6 = f6*16 + C2_f6_z[__min(15,__max(0,(z)-(1-1)))];

  f7 = 0;
  f7 = f7*16 + C2_f7_z[__min(15,__max(0,(z)-(1-1)))];

  fa = 0;
  fa = fa*16 + C2_fa_z[__min(15,__max(0,(z)-(1-1)))];
  fa = fa*2 + (((ci)>0+(1-1)));

  fb = 0;
  fb = fb*16 + C2_fb_z[__min(15,__max(0,(z)-(1-1)))];
  fb = fb*16 + C2_fb_ba[__min(30,__max(0,(ba)-(1-1)))];

  fc = 0;
  fc = fc*16 + C2_fc_z[__min(15,__max(0,(z)-(1-1)))];
  fc = fc*24 + C2_fc_xu[__min(23,__max(0,(xu)-(1-1)))];

  fd = 0;
  fd = fd*16 + C2_fd_z[__min(15,__max(0,(z)-(1-1)))];
  fd = fd*2 + (((ci)>0+(1-1)));

  fe = 0;
  fe = fe*16 + C2_fe_z[__min(15,__max(0,(z)-(1-1)))];
  fe = fe*2 + (((ci)>0+(1-1)));
  c[0] = T.C2_F0+f0; c[1] = T.C2_F1+f1; c[2] = T.C2_F2+f2; c[3] = T.C2_F3+f3;
  if( z>1 ) { c[4] = T.C2_F4+f4; c[5] = T.C2_F5+f5; c[6] = T.C2_F6+f6; c[7] = T.C2_F7+f7; }
  m[0] = C2_FA_AT+uint(fa); m[1] = C2_FB_AT+uint(fb); m[2] = C2_FC_AT+uint(fc); m[3] = C2_FD_AT+uint(fd); m[4] = C2_FE_AT+uint(fe);
}
static INLINE void C2_mid( C2_T& T, Prob** c, uint* m, int ci, int k, int bd, int ba, int bg, int bo, int bp, int xu, int sg, int up, int a, int lo ) {
  int m0,m1,m2,m3,m4,m5,m6,m7,ma,mb,mc,md,me;

  m0 = 0;
  m0 = m0*8 + C2_m0_a[__min(7,__max(0,(a)-(1-1)))];
  m0 = m0*8 + C2_m0_lo[__min(7,__max(0,(lo)-(1-1)))];
  m0 = m0*2 + (((ci)>0+(1-1)));
  m0 = (m0<<6) + (((k)&63)); // 111111

  m1 = 0;
  m1 = m1*8 + C2_m1_a[__min(7,__max(0,(a)-(1-1)))];
  m1 = m1*8 + C2_m1_lo[__min(7,__max(0,(lo)-(1-1)))];
  m1 = m1*16 + C2_m1_ba[__min(30,__max(0,(ba)-(1-1)))];

  m2 = 0;
  m2 = m2*8 + C2_m2_a[__min(7,__max(0,(a)-(1-1)))];
  m2 = m2*8 + C2_m2_lo[__min(7,__max(0,(lo)-(1-1)))];
  m2 = m2*24 + C2_m2_xu[__min(23,__max(0,(xu)-(1-1)))];

  m3 = 0;
  m3 = m3*8 + C2_m3_a[__min(7,__max(0,(a)-(1-1)))];
  m3 = m3*8 + C2_m3_lo[__min(7,__max(0,(lo)-(1-1)))];
  m3 = m3*16 + C2_m3_bg[__min(30,__max(0,(bg)-(1-1)))];

  m4 = 0;
  m4 = m4*8 + C2_m4_a[__min(7,__max(0,(a)-(1-1)))];
  m4 = m4*8 + C2_m4_lo[__min(7,__max(0,(lo)-(1-1)))];

  m5 = 0;
  m5 = m5*8 + C2_m5_a[__min(7,__max(0,(a)-(1-1)))];
  m5 = m5*8 + C2_m5_lo[__min(7,__max(0,(lo)-(1-1)))];

  m6 = 0;
  m6 = m6*8 + C2_m6_a[__min(7,__max(0,(a)-(1-1)))];
  m6 = m6*8 + C2_m6_lo[__min(7,__max(0,(lo)-(1-1)))];

  m7 = 0;
  m7 = m7*8 + C2_m7_a[__min(7,__max(0,(a)-(1-1)))];
  m7 = m7*8 + C2_m7_lo[__min(7,__max(0,(lo)-(1-1)))];

  ma = 0;
  ma = ma*8 + C2_ma_a[__min(7,__max(0,(a)-(1-1)))];
  ma = ma*8 + C2_ma_lo[__min(7,__max(0,(lo)-(1-1)))];

  mb = 0;
  mb = mb*8 + C2_mb_a[__min(7,__max(0,(a)-(1-1)))];
  mb = mb*16 + C2_mb_ba[__min(30,__max(0,(ba)-(1-1)))];

  mc = 0;
  mc = mc*8 + C2_mc_a[__min(7,__max(0,(a)-(1-1)))];

  md = 0;
  md = md*8 + C2_md_a[__min(7,__max(0,(a)-(1-1)))];

  me = 0;
  me = me*8 + C2_me_a[__min(7,__max(0,(a)-(1-1)))];
  me = me*8 + C2_me_lo[__min(7,__max(0,(lo)-(1-1)))];
  c[0] = T.C2_M0+m0; c[1] = T.C2_M1+m1; c[2] = T.C2_M2+m2; c[3] = T.C2_M3+m3; c[4] = T.C2_M4+m4; c[5] = T.C2_M5+m5; c[6] = T.C2_M6+m6; c[7] = T.C2_M7+m7;
  m[0] = C2_MA_AT+uint(ma); m[1] = C2_MB_AT+uint(mb); m[2] = C2_MC_AT+uint(mc); m[3] = C2_MD_AT+uint(md); m[4] = C2_ME_AT+uint(me);
}

// The numbers, within what they can be
#define N(n,lo,hi) static const int C2_N_##n = tc_clamp( C2_##n, lo, hi );
N(lz,1,N_MAX) N(ls,1,N_MAX) N(lf,1,N_MAX) N(lm,1,N_MAX) N(cn,1,63) N(ra,0,8000) N(rb,1,1000) N(rd,1,255) N(ta,0,2000) N(tb,1,1000) N(td,1,255)
N(wg,1,1023) N(wp,1,511) N(wm,1,100) N(i0,0,65536) N(i1,0,65536) N(i2,0,65536)
N(j0,0,65536) N(j1,0,65536) N(j2,0,65536) N(j3,0,65536) N(j4,0,65536) N(j5,0,65536) N(j6,0,65536) N(j7,0,65536)
N(ha,0,16) N(hb,0,16) N(hc,0,16) N(hd,0,16) N(qa,1,31) N(qg,1,31) N(qo,1,31) N(qp,1,31) N(no,0,7) N(id,0,7)
N(la,1,15) N(lb,0,4096) N(lc,1,8) N(ld,1,15) N(le,0,4096) N(lg,1,16) N(ya,0,15) N(yb,0,15) N(yc,0,31) N(yd,1,31) N(dl,1,10) N(de,1,255)
#undef N
