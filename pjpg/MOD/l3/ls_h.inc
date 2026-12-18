
static const byte H3_ls_a0_qa[8+1]={ 0,1,2,2,3,4,4,4,5 };
static const byte H3_ls_a0_conf[15+1]={ 0,1,2,3,4,5,6,6,6,7,7,7,8,8,9,9 };

static const byte H3_ls_a1_qb[8+1]={ 0,0,1,2,3,4,5,5,6 };
static const byte H3_ls_a1_ctxr[15+1]={ 0,1,2,2,3,3,4,5,5,6,6,7,7,7,7,8 };

static const byte H3_ls_m0_qc[8+1]={ 0,1,1,2,2,3,3,4,4 };

static const byte H3_ls_m1_par[3+1]={ 0,1,2,3 };
static const byte H3_ls_m1_qb[8+1]={ 0,1,1,2,3,4,4,5,5 };

static const byte H3_ls_m2_spread[15+1]={ 0,1,2,2,3,3,3,3,3,3,3,4,4,4,4,4 };
static const byte H3_ls_m2_qa[8+1]={ 0,1,2,3,4,5,5,6,7 };
static const byte H3_ls_m2_qc[8+1]={ 0,1,2,2,3,3,4,4,4 };

static const byte H3_ls_x0_conf[15+1]={ 0,0,0,0,1,1,1,1,1,1,1,2,3,3,3,4 };

static const byte H3_ls_x1_ctxr[15+1]={ 0,1,2,3,4,5,5,6,7,8,9,10,11,11,11,12 };
static const byte H3_ls_x1_conf[15+1]={ 0,0,0,0,0,0,1,2,3,4,5,5,5,5,6,7 };

static const byte H3_ls_x10_d0[30+1]={ 0,1,1,2,3,4,5,6,7,8,9,9,10,10,11,11,11,12,13,14,15,16,16,17,18,19,20,20,21,21,22 };
static const byte H3_ls_x10_d1[30+1]={ 0,1,1,2,3,4,5,6,7,8,9,10,11,12,12,13,14,14,14,15,15,16,17,18,19,20,21,22,22,23,23 };

static const byte H3_ls_x11_spread[15+1]={ 0,0,0,1,1,1,1,2,2,3,3,3,4,5,6,7 };
static const byte H3_ls_x11_par[3+1]={ 0,1,2,3 };
static const byte H3_ls_x11_cls[3+1]={ 0,1,2,3 };

static const byte H3_ls_x12_aal[15+1]={ 0,1,2,3,4,5,6,6,7,8,9,10,11,12,12,12 };

static const byte H3_ls_x13_act[15+1]={ 0,1,2,3,4,5,6,6,6,7,7,7,8,9,9,9 };
static const byte H3_ls_x13_qa[8+1]={ 0,1,2,3,4,5,6,7,8 };
static const byte H3_ls_x13_qb[8+1]={ 0,1,2,3,4,5,6,7,8 };
static const byte H3_ls_x13_qc[8+1]={ 0,1,2,3,4,5,6,7,8 };

static const byte H3_ls_x14_frac[7+1]={ 0,0,0,0,0,1,2,3 };
static const byte H3_ls_x14_spread[15+1]={ 0,1,1,1,1,2,3,4,5,6,7,8,9,10,11,12 };
static const byte H3_ls_x14_lvl[15+1]={ 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15 };

static const byte H3_ls_x15_ctxr[15+1]={ 0,1,2,2,2,2,3,3,4,5,6,7,8,9,10,11 };
static const byte H3_ls_x15_act[15+1]={ 0,1,2,3,4,5,5,6,7,7,8,9,9,9,10,11 };
static const byte H3_ls_x15_xr[30+1]={ 0,1,1,1,2,3,3,3,4,4,4,4,5,5,5,6,6,7,7,7,8,8,8,9,9,10,10,11,11,12,13 };

static const byte H3_ls_x2_qb[8+1]={ 0,1,2,3,3,3,4,4,5 };
static const byte H3_ls_x2_qc[8+1]={ 0,0,1,2,3,4,5,5,6 };

static const byte H3_ls_x3_sra[16+1]={ 0,1,1,1,1,2,2,3,4,5,6,6,7,7,7,7,8 };
static const byte H3_ls_x3_srl[16+1]={ 0,1,1,1,1,1,2,3,4,5,6,6,6,7,7,7,8 };
static const byte H3_ls_x3_cls[3+1]={ 0,1,2,3 };

static const byte H3_ls_x4_lvl[15+1]={ 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15 };
static const byte H3_ls_x4_conf[15+1]={ 0,1,1,2,3,4,4,5,6,6,7,8,8,9,10,11 };

static const byte H3_ls_x5_act[15+1]={ 0,0,1,1,1,2,3,4,5,6,7,8,9,10,11,12 };
static const byte H3_ls_x5_spread[15+1]={ 0,1,1,1,1,2,3,4,5,6,7,8,8,8,8,8 };
static const byte H3_ls_x5_par[3+1]={ 0,1,2,3 };

static const byte H3_ls_x6_cls[3+1]={ 0,1,2,3 };
static const byte H3_ls_x6_conf[15+1]={ 0,1,1,1,1,1,1,1,2,3,3,3,3,4,4,5 };
static const byte H3_ls_x6_xr[30+1]={ 0,1,1,2,3,3,4,5,5,6,6,7,7,7,8,8,8,9,9,9,10,10,11,11,12,13,14,14,15,15,16 };

static const byte H3_ls_x7_qa[8+1]={ 0,1,2,2,3,4,4,5,6 };
static const byte H3_ls_x7_qb[8+1]={ 0,1,2,2,3,4,4,5,6 };
static const byte H3_ls_x7_qc[8+1]={ 0,0,1,1,2,2,2,3,3 };
static const byte H3_ls_x7_conf[15+1]={ 0,1,1,1,2,2,2,3,3,4,5,6,7,7,7,7 };

static const byte H3_ls_x8_d4[30+1]={ 0,1,1,2,2,3,3,4,4,4,5,5,6,7,7,8,8,9,10,11,11,12,13,13,14,14,15,15,16,16,17 };
static const byte H3_ls_x8_conf[15+1]={ 0,0,1,1,1,1,2,2,2,3,3,3,4,4,4,5 };
static const byte H3_ls_x8_cls[3+1]={ 0,1,2,3 };

static const byte H3_ls_x9_d2[30+1]={ 0,1,2,2,3,4,4,5,5,6,7,7,8,8,8,9,10,10,11,12,13,14,15,15,16,17,17,18,18,19,20 };
static const byte H3_ls_x9_d3[30+1]={ 0,1,1,2,2,3,4,5,6,7,8,9,10,11,11,12,13,13,13,14,14,14,15,16,17,18,19,20,21,22,23 };



static const int H3_ls_lim = (640+0) * (1);
static const int H3_ls_limz = (1023+0) * (1);
static const int H3_ls_psn = (16+0) * (1);
static const int H3_ls_lr = (320+0) * (1);
static const int H3_ls_lrb = (544+0) * (1);
static const int H3_ls_lrf = (128+0) * (1);
static const int H3_ls_lrp = (0+0) * (1);
static const int H3_ls_lrfp = (0+0) * (1);
static const int H3_ls_lkz = (18+0) * (1);
static const int H3_ls_lks = (48+0) * (1);
static const int H3_ls_lke = (21+0) * (1);
static const int H3_ls_lkm = (16+0) * (1);
static const int H3_ls_fkz = (16+0) * (1);
static const int H3_ls_fks = (16+0) * (1);
static const int H3_ls_fke = (16+0) * (1);
static const int H3_ls_fkm = (16+0) * (1);
static const int H3_ls_arz = (6+0) * (1);
static const int H3_ls_ars = (7+0) * (1);
static const int H3_ls_are = (7+0) * (1);
static const int H3_ls_arm = (7+0) * (1);
static const int H3_ls_bz0 = (4+0) * (1);
static const int H3_ls_bz1 = (4+0) * (1);
static const int H3_ls_bz2 = (5+0) * (1);
static const int H3_ls_bs0 = (1+0) * (1);
static const int H3_ls_bs1 = (4+0) * (1);
static const int H3_ls_bs2 = (6+0) * (1);
static const int H3_ls_be0 = (1+0) * (1);
static const int H3_ls_be1 = (4+0) * (1);
static const int H3_ls_be2 = (4+0) * (1);
static const int H3_ls_bm0 = (4+0) * (1);
static const int H3_ls_bm1 = (1+0) * (1);
static const int H3_ls_bm2 = (4+0) * (1);
static const int H3_ls_h0 = (12+0) * (1);
static const int H3_ls_h1 = (12+0) * (1);
static const int H3_ls_h2 = (12+0) * (1);
static const int H3_ls_h3 = (12+0) * (1);
static const int H3_ls_h4 = (12+0) * (1);
static const int H3_ls_h5 = (12+0) * (1);
static const int H3_ls_h6 = (12+0) * (1);
static const int H3_ls_h7 = (12+0) * (1);
static const int H3_ls_h8 = (12+0) * (1);
static const int H3_ls_h9 = (12+0) * (1);
static const int H3_ls_h10 = (12+0) * (1);
static const int H3_ls_h11 = (12+0) * (1);
static const int H3_ls_h12 = (12+0) * (1);
static const int H3_ls_h13 = (12+0) * (1);
static const int H3_ls_h14 = (12+0) * (1);
static const int H3_ls_h15 = (12+0) * (1);


static const long long H3_ls_a0_Volume = tc_vmul(tc_vmul(tc_vmul(1, 6), 3), 10); // 180
static const long long H3_ls_a1_Volume = tc_vmul(tc_vmul(tc_vmul(1, 7), 9), 2); // 126
static const long long H3_ls_m0_Volume = tc_vmul(tc_vmul(1, 3), 5); // 15
static const long long H3_ls_m1_Volume = tc_vmul(tc_vmul(1, 4), 6); // 24
static const long long H3_ls_m2_Volume = tc_vmul(tc_vmul(tc_vmul(1, 5), 8), 5); // 200
static const long long H3_ls_x0_Volume = tc_vmul(tc_vmul(tc_vmul(1, 5), 2), 1); // 10
static const long long H3_ls_x1_Volume = tc_vmul(tc_vmul(tc_vmul(1, 13), 8), 2); // 208
static const long long H3_ls_x10_Volume = tc_vmul(tc_vmul(tc_vmul(1, 23), 24), 1); // 552
static const long long H3_ls_x11_Volume = tc_vmul(tc_vmul(tc_vmul(1, 8), 4), 4); // 128
static const long long H3_ls_x12_Volume = tc_vmul(tc_vmul(tc_vmul(1, 13), 3), 1); // 39
static const long long H3_ls_x13_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 10), 9), 9), 9); // 21870
static const long long H3_ls_x14_Volume = tc_vmul(tc_vmul(tc_vmul(1, 4), 13), 16); // 832
static const long long H3_ls_x15_Volume = tc_vmul(tc_vmul(tc_vmul(1, 12), 12), 14); // 2016
static const long long H3_ls_x2_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 1), 6), 7), 2); // 84
static const long long H3_ls_x3_Volume = tc_vmul(tc_vmul(tc_vmul(1, 9), 9), 4); // 324
static const long long H3_ls_x4_Volume = tc_vmul(tc_vmul(tc_vmul(1, 16), 12), 3); // 576
static const long long H3_ls_x5_Volume = tc_vmul(tc_vmul(tc_vmul(1, 13), 9), 4); // 468
static const long long H3_ls_x6_Volume = tc_vmul(tc_vmul(tc_vmul(1, 4), 6), 17); // 408
static const long long H3_ls_x7_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 7), 7), 4), 8), 2); // 3136
static const long long H3_ls_x8_Volume = tc_vmul(tc_vmul(tc_vmul(1, 18), 6), 4); // 432
static const long long H3_ls_x9_Volume = tc_vmul(tc_vmul(tc_vmul(1, 21), 24), 2); // 1008
static const long long H3_ls_z_Volume = tc_vmul(1, 2); // 2

#define H3_ls_USES(X) X(conf) X(par) X(ctxr) X(cls) X(qb) X(qc) X(sra) X(srl) X(lvl) X(act) X(spread) X(xr) X(qa) X(d4) X(d2) X(d3) X(d0) X(d1) X(aal) X(gdir) X(frac)

struct H3_ls_T {
  u32 H3_ls_T0[tc_rows(H3_ls_x0_Volume, H3_ls_h0) * 16];
  u32 H3_ls_T1[tc_rows(H3_ls_x1_Volume, H3_ls_h1) * 16];
  u32 H3_ls_T2[tc_rows(H3_ls_x2_Volume, H3_ls_h2) * 16];
  u32 H3_ls_T3[tc_rows(H3_ls_x3_Volume, H3_ls_h3) * 16];
  u32 H3_ls_T4[tc_rows(H3_ls_x4_Volume, H3_ls_h4) * 16];
  u32 H3_ls_T5[tc_rows(H3_ls_x5_Volume, H3_ls_h5) * 16];
  u32 H3_ls_T6[tc_rows(H3_ls_x6_Volume, H3_ls_h6) * 16];
  u32 H3_ls_T7[tc_rows(H3_ls_x7_Volume, H3_ls_h7) * 16];
  u32 H3_ls_T8[tc_rows(H3_ls_x8_Volume, H3_ls_h8) * 16];
  u32 H3_ls_T9[tc_rows(H3_ls_x9_Volume, H3_ls_h9) * 16];
  u32 H3_ls_T10[tc_rows(H3_ls_x10_Volume, H3_ls_h10) * 16];
  u32 H3_ls_T11[tc_rows(H3_ls_x11_Volume, H3_ls_h11) * 16];
  u32 H3_ls_T12[tc_rows(H3_ls_x12_Volume, H3_ls_h12) * 16];
  u32 H3_ls_T13[tc_rows(H3_ls_x13_Volume, H3_ls_h13) * 16];
  u32 H3_ls_T14[tc_rows(H3_ls_x14_Volume, H3_ls_h14) * 16];
  u32 H3_ls_T15[tc_rows(H3_ls_x15_Volume, H3_ls_h15) * 16];
  u32 H3_ls_Z[H3_ls_z_Volume * 24 * 16];
  u32 H3_ls_G[24 * 8];
  
  /* Total bytes this module's Table() members occupy -- a constant here, since
   * Const mode has already folded every count. */
  static constexpr unsigned long long H3_ls_Size = 0
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x0_Volume, H3_ls_h0) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x1_Volume, H3_ls_h1) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x2_Volume, H3_ls_h2) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x3_Volume, H3_ls_h3) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x4_Volume, H3_ls_h4) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x5_Volume, H3_ls_h5) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x6_Volume, H3_ls_h6) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x7_Volume, H3_ls_h7) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x8_Volume, H3_ls_h8) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x9_Volume, H3_ls_h9) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x10_Volume, H3_ls_h10) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x11_Volume, H3_ls_h11) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x12_Volume, H3_ls_h12) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x13_Volume, H3_ls_h13) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x14_Volume, H3_ls_h14) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ls_x15_Volume, H3_ls_h15) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(H3_ls_z_Volume * 24 * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(24 * 8);
  void H3_ls_Init( void ) {}
  void H3_ls_Quit( void ) {}
};
