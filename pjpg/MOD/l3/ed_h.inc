
static const byte H3_ed_a0_sur[3+1]={ 0,1,2,3 };
static const byte H3_ed_a0_pbl[30+1]={ 0,1,1,1,1,2,3,3,4,5,6,6,6,6,6,6,6,6,6,6,6,6,7,8,8,9,9,9,9,10,11 };

static const byte H3_ed_a1_pbl[30+1]={ 0,0,0,1,1,1,1,2,2,2,2,2,2,2,2,3,4,4,4,4,5,5,5,6,6,6,7,8,8,8,8 };
static const byte H3_ed_a1_conf[3+1]={ 0,1,2,3 };

static const byte H3_ed_m0_sur[3+1]={ 0,1,2,3 };

static const byte H3_ed_m1_ei[13+1]={ 0,1,2,3,4,4,4,5,6,7,8,9,10,10 };

static const byte H3_ed_m2_sur[3+1]={ 0,1,2,3 };
static const byte H3_ed_m2_pbl[30+1]={ 0,0,1,1,2,2,2,2,3,3,3,3,4,4,5,5,6,6,7,7,7,8,8,8,8,8,9,9,10,10,10 };

static const byte H3_ed_x0_ei[13+1]={ 0,1,2,3,4,5,6,7,8,9,10,11,12,13 };
static const byte H3_ed_x0_ps[30+1]={ 0,0,0,1,1,1,1,1,1,2,3,4,4,4,5,5,5,5,6,7,7,8,9,9,9,10,10,10,10,10,11 };

static const byte H3_ed_x1_p2[30+1]={ 0,1,2,3,4,5,6,7,8,8,9,9,9,10,10,10,10,11,11,11,11,11,12,12,13,14,15,16,17,18,19 };
static const byte H3_ed_x1_p1[30+1]={ 0,1,2,3,4,5,6,7,8,9,10,11,11,12,12,12,12,12,13,13,14,15,16,17,18,19,20,21,22,23,24 };
static const byte H3_ed_x1_an[17+1]={ 0,0,0,0,1,1,1,2,2,2,2,3,3,3,3,3,3,3 };

static const byte H3_ed_x2_ei[13+1]={ 0,1,2,3,4,5,6,7,8,9,10,11,12,13 };
static const byte H3_ed_x2_left[7+1]={ 0,0,1,2,3,4,4,5 };
static const byte H3_ed_x2_lact[14+1]={ 0,1,1,1,1,1,1,2,2,3,3,4,4,4,5 };
static const byte H3_ed_x2_inn[7+1]={ 0,0,1,1,2,2,3,3 };
static const byte H3_ed_x2_e2d[7+1]={ 0,0,0,0,1,2,3,3 };

static const byte H3_ed_x3_ei[13+1]={ 0,1,2,3,4,5,6,7,8,8,9,10,11,12 };

static const byte H3_ed_x4_lact[15+1]={ 0,1,1,1,1,1,2,2,3,4,4,5,6,7,7,8 };
static const byte H3_ed_x4_xpx[30+1]={ 0,0,0,1,1,2,2,3,4,5,6,6,7,7,8,8,8,9,9,10,10,11,12,13,14,15,16,16,17,17,17 };
static const byte H3_ed_x4_xpbl[30+1]={ 0,1,2,3,4,5,6,7,7,7,7,8,8,9,9,10,11,11,11,11,12,12,12,12,13,14,15,16,17,18,19 };

static const byte H3_ed_x5_svn[16+1]={ 0,1,1,1,2,2,3,4,5,6,7,8,8,9,9,10,11 };
static const byte H3_ed_x5_sin[16+1]={ 0,0,0,0,1,1,1,2,3,4,5,5,5,6,6,6,6 };
static const byte H3_ed_x5_an[17+1]={ 0,1,2,2,2,2,3,3,4,4,5,5,5,5,6,6,6,6 };

static const byte H3_ed_x6_e2d[6+1]={ 0,1,2,3,4,4,4 };
static const byte H3_ed_x6_r1[31+1]={ 0,0,0,0,0,0,0,1,1,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,15,15,16,16,16,16,16,16 };
static const byte H3_ed_x6_r2[31+1]={ 0,0,0,0,0,0,0,1,1,1,1,1,2,2,2,2,3,4,4,5,5,5,6,6,6,6,7,7,7,7,7,8 };

static const byte H3_ed_x7_ei[13+1]={ 0,1,2,3,4,5,5,6,7,8,9,10,11,12 };
static const byte H3_ed_x7_act[15+1]={ 0,1,2,3,3,4,4,5,5,5,6,6,7,7,8,9 };
static const byte H3_ed_x7_lact[14+1]={ 0,1,1,1,1,1,1,1,2,2,3,3,4,5,5 };
static const byte H3_ed_x7_inn[7+1]={ 0,0,0,1,1,2,2,3 };
static const byte H3_ed_x7_left[7+1]={ 0,0,1,1,2,2,3,3 };



static const int H3_ed_lim = (464+0) * (1);
static const int H3_ed_limz = (193+0) * (1);
static const int H3_ed_psn = (15+0) * (1);
static const int H3_ed_lr = (296+0) * (1);
static const int H3_ed_lrb = (512+0) * (1);
static const int H3_ed_lrf = (128+0) * (1);
static const int H3_ed_lrp = (130+0) * (1);
static const int H3_ed_lrfp = (125+0) * (1);
static const int H3_ed_lkz = (16+0) * (1);
static const int H3_ed_lks = (47+0) * (1);
static const int H3_ed_lke = (17+0) * (1);
static const int H3_ed_lkm = (23+0) * (1);
static const int H3_ed_fkz = (0+0) * (1);
static const int H3_ed_fks = (4+0) * (1);
static const int H3_ed_fke = (0+0) * (1);
static const int H3_ed_fkm = (5+0) * (1);
static const int H3_ed_arz = (7+0) * (1);
static const int H3_ed_ars = (7+0) * (1);
static const int H3_ed_are = (7+0) * (1);
static const int H3_ed_arm = (10+0) * (1);
static const int H3_ed_bz0 = (4+0) * (1);
static const int H3_ed_bz1 = (4+0) * (1);
static const int H3_ed_bz2 = (4+0) * (1);
static const int H3_ed_bs0 = (7+0) * (1);
static const int H3_ed_bs1 = (2+0) * (1);
static const int H3_ed_bs2 = (5+0) * (1);
static const int H3_ed_be0 = (4+0) * (1);
static const int H3_ed_be1 = (4+0) * (1);
static const int H3_ed_be2 = (4+0) * (1);
static const int H3_ed_bm0 = (7+0) * (1);
static const int H3_ed_bm1 = (4+0) * (1);
static const int H3_ed_bm2 = (4+0) * (1);
static const int H3_ed_h0 = (16+0) * (1);
static const int H3_ed_h1 = (15+0) * (1);
static const int H3_ed_h2 = (14+0) * (1);
static const int H3_ed_h3 = (15+0) * (1);
static const int H3_ed_h4 = (15+0) * (1);
static const int H3_ed_h5 = (14+0) * (1);
static const int H3_ed_h6 = (16+0) * (1);
static const int H3_ed_h7 = (16+0) * (1);


static const long long H3_ed_a0_Volume = tc_vmul(tc_vmul(tc_vmul(1, 4), 12), 2); // 96
static const long long H3_ed_a1_Volume = tc_vmul(tc_vmul(tc_vmul(1, 2), 9), 4); // 72
static const long long H3_ed_m0_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), 4), 1), 1); // 8
static const long long H3_ed_m1_Volume = tc_vmul(tc_vmul(tc_vmul(1, 2), 11), 2); // 44
static const long long H3_ed_m2_Volume = tc_vmul(tc_vmul(tc_vmul(1, 2), 4), 11); // 88
static const long long H3_ed_x0_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 14), 1), 12), 2), 3), 2); // 2016
static const long long H3_ed_x1_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 1), 20), 25), 1), 4), 3), 2); // 12000
static const long long H3_ed_x2_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 14), 2), 1), 6), 1), 6), 4), 4), 1); // 16128
static const long long H3_ed_x3_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 13), 1), 1), 2); // 26
static const long long H3_ed_x4_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 1), 1), 1), 9), 18), 20); // 3240
static const long long H3_ed_x5_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 1), 12), 7), 1), 7), 2), 3), 3); // 10584
static const long long H3_ed_x6_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 5), 1), 17), 9), 1), 3), 2), 2), 1), 2); // 18360
static const long long H3_ed_x7_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 13), 10), 1), 2), 1), 6), 4), 4); // 24960
static const long long H3_ed_z_Volume = tc_vmul(1, 2); // 2

#define H3_ed_USES(X) X(ei) X(ps) X(cls) X(act) X(left) X(p2) X(p1) X(an) X(nz) X(cnt) X(lact) X(inn) X(e2d) X(xpx) X(xpbl) X(svn) X(sin) X(pn) X(r1) X(r2) X(pbq) X(tm) X(sur) X(pbl) X(conf)

struct H3_ed_T {
  u32 H3_ed_T0[tc_rows(H3_ed_x0_Volume, H3_ed_h0) * 16];
  u32 H3_ed_T1[tc_rows(H3_ed_x1_Volume, H3_ed_h1) * 16];
  u32 H3_ed_T2[tc_rows(H3_ed_x2_Volume, H3_ed_h2) * 16];
  u32 H3_ed_T3[tc_rows(H3_ed_x3_Volume, H3_ed_h3) * 16];
  u32 H3_ed_T4[tc_rows(H3_ed_x4_Volume, H3_ed_h4) * 16];
  u32 H3_ed_T5[tc_rows(H3_ed_x5_Volume, H3_ed_h5) * 16];
  u32 H3_ed_T6[tc_rows(H3_ed_x6_Volume, H3_ed_h6) * 16];
  u32 H3_ed_T7[tc_rows(H3_ed_x7_Volume, H3_ed_h7) * 16];
  u32 H3_ed_Z[H3_ed_z_Volume * 24 * 16];
  u32 H3_ed_G[24 * 8];
  
  /* Total bytes this module's Table() members occupy -- a constant here, since
   * Const mode has already folded every count. */
  static constexpr unsigned long long H3_ed_Size = 0
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ed_x0_Volume, H3_ed_h0) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ed_x1_Volume, H3_ed_h1) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ed_x2_Volume, H3_ed_h2) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ed_x3_Volume, H3_ed_h3) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ed_x4_Volume, H3_ed_h4) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ed_x5_Volume, H3_ed_h5) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ed_x6_Volume, H3_ed_h6) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_ed_x7_Volume, H3_ed_h7) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(H3_ed_z_Volume * 24 * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(24 * 8);
  void H3_ed_Init( void ) {}
  void H3_ed_Quit( void ) {}
};
