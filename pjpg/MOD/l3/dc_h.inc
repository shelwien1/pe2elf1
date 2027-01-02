
static const byte H3_dc_a0_conf[15+1]={ 0,1,2,3,4,5,6,6,7,7,7,7,7,7,7,7 };

static const byte H3_dc_a1_sur[3+1]={ 0,1,2,3 };
static const byte H3_dc_a1_ctxr[15+1]={ 0,0,0,0,0,0,0,1,1,1,1,2,3,3,3,3 };

static const byte H3_dc_m0_sur[3+1]={ 0,1,2,3 };

static const byte H3_dc_m1_gla[15+1]={ 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15 };

static const byte H3_dc_m2_spread[15+1]={ 0,1,2,2,3,4,5,6,6,7,7,8,8,8,9,9 };

static const byte H3_dc_x0_gla[15+1]={ 0,1,1,1,2,3,4,5,5,6,7,8,9,10,10,11 };

static const byte H3_dc_x1_gd2[15+1]={ 0,0,0,0,1,1,2,3,4,4,5,6,6,7,8,9 };
static const byte H3_dc_x1_act[15+1]={ 0,1,1,1,1,2,2,2,2,2,2,2,2,2,2,3 };
static const byte H3_dc_x1_spread[15+1]={ 0,1,1,2,2,2,2,2,3,3,3,3,4,4,4,4 };

static const byte H3_dc_x2_d4[31+1]={ 0,0,1,1,1,1,1,1,1,1,1,2,2,2,3,4,5,6,7,8,9,9,9,10,10,10,10,10,10,10,10,11 };
static const byte H3_dc_x2_conf[15+1]={ 0,0,0,0,0,0,0,1,1,1,2,2,2,2,3,3 };

static const byte H3_dc_x3_d2[31+1]={ 0,0,0,1,1,1,1,1,1,1,2,2,2,2,3,3,4,5,6,6,6,7,7,7,7,7,7,7,8,8,8,8 };
static const byte H3_dc_x3_d3[31+1]={ 0,0,1,1,1,1,1,1,1,1,1,1,2,2,2,3,4,5,6,6,7,7,7,7,7,7,7,7,8,8,8,8 };
static const byte H3_dc_x3_d1[21+1]={ 0,0,0,0,0,0,0,0,0,0,0,0,1,1,1,2,2,2,3,3,4,4 };

static const byte H3_dc_x4_d0[31+1]={ 0,0,1,1,1,1,1,1,1,1,1,1,1,1,1,2,3,4,5,5,5,5,5,5,5,5,5,5,5,5,5,6 };
static const byte H3_dc_x4_d1[31+1]={ 0,0,0,1,1,1,1,1,1,1,2,2,2,3,3,3,4,5,6,6,6,6,7,7,7,7,7,7,7,7,8,8 };
static const byte H3_dc_x4_d3[20+1]={ 0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,2,2,3,3,4,4 };

static const byte H3_dc_x5_gd2[15+1]={ 0,0,0,0,1,1,2,3,4,5,6,7,7,8,9,10 };
static const byte H3_dc_x5_aal[15+1]={ 0,0,0,1,1,1,2,2,2,3,3,3,4,4,4,4 };
static const byte H3_dc_x5_d3[20+1]={ 0,0,0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3 };

static const byte H3_dc_x6_spread[15+1]={ 0,0,0,0,0,0,1,1,1,1,2,2,2,2,2,3 };
static const byte H3_dc_x6_d2[21+1]={ 0,0,1,1,1,1,1,1,1,1,1,2,2,3,3,4,5,6,7,8,9,9 };
static const byte H3_dc_x6_d0[22+1]={ 0,0,0,0,0,0,0,1,1,1,1,1,1,1,2,3,4,5,5,6,6,6,7 };

static const byte H3_dc_x7_spread[15+1]={ 0,1,1,1,1,2,3,4,4,5,5,5,6,6,7,7 };



static const int H3_dc_lim = (1008+0) * (1);
static const int H3_dc_limz = (264+0) * (1);
static const int H3_dc_psn = (12+0) * (1);
static const int H3_dc_lr = (290+0) * (1);
static const int H3_dc_lrb = (148+0) * (1);
static const int H3_dc_lrf = (128+0) * (1);
static const int H3_dc_lrp = (254+0) * (1);
static const int H3_dc_lrfp = (103+0) * (1);
static const int H3_dc_lkz = (20+0) * (1);
static const int H3_dc_lks = (63+0) * (1);
static const int H3_dc_lke = (17+0) * (1);
static const int H3_dc_lkm = (16+0) * (1);
static const int H3_dc_fkz = (3+0) * (1);
static const int H3_dc_fks = (16+0) * (1);
static const int H3_dc_fke = (1+0) * (1);
static const int H3_dc_fkm = (3+0) * (1);
static const int H3_dc_arz = (7+0) * (1);
static const int H3_dc_ars = (7+0) * (1);
static const int H3_dc_are = (7+0) * (1);
static const int H3_dc_arm = (12+0) * (1);
static const int H3_dc_bz0 = (2+0) * (1);
static const int H3_dc_bz1 = (5+0) * (1);
static const int H3_dc_bz2 = (1+0) * (1);
static const int H3_dc_bs0 = (7+0) * (1);
static const int H3_dc_bs1 = (2+0) * (1);
static const int H3_dc_bs2 = (0+0) * (1);
static const int H3_dc_be0 = (4+0) * (1);
static const int H3_dc_be1 = (4+0) * (1);
static const int H3_dc_be2 = (4+0) * (1);
static const int H3_dc_bm0 = (7+0) * (1);
static const int H3_dc_bm1 = (3+0) * (1);
static const int H3_dc_bm2 = (4+0) * (1);
static const int H3_dc_h0 = (16+0) * (1);
static const int H3_dc_h1 = (16+0) * (1);
static const int H3_dc_h2 = (16+0) * (1);
static const int H3_dc_h3 = (16+0) * (1);
static const int H3_dc_h4 = (16+0) * (1);
static const int H3_dc_h5 = (16+0) * (1);
static const int H3_dc_h6 = (16+0) * (1);
static const int H3_dc_h7 = (9+0) * (1);


static const long long H3_dc_a0_Volume = tc_vmul(tc_vmul(1, 2), 8); // 16
static const long long H3_dc_a1_Volume = tc_vmul(tc_vmul(tc_vmul(1, 4), 4), 2); // 32
static const long long H3_dc_m0_Volume = tc_vmul(tc_vmul(tc_vmul(1, 2), 4), 1); // 8
static const long long H3_dc_m1_Volume = tc_vmul(tc_vmul(tc_vmul(1, 2), 16), 1); // 32
static const long long H3_dc_m2_Volume = tc_vmul(tc_vmul(1, 2), 10); // 20
static const long long H3_dc_x0_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 12), 3), 3), 1), 2), 2), 3), 2); // 2592
static const long long H3_dc_x1_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 10), 4), 5), 1), 2), 2), 2), 1), 3); // 4800
static const long long H3_dc_x2_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 1), 12), 4), 2), 3), 2), 3); // 1728
static const long long H3_dc_x3_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 9), 9), 1), 1), 1), 1), 3), 5), 2); // 2430
static const long long H3_dc_x4_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 7), 9), 1), 2), 2), 5), 1), 2), 1), 1); // 2520
static const long long H3_dc_x5_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 11), 5), 3), 2), 4), 1), 1), 1), 2); // 2640
static const long long H3_dc_x6_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 4), 1), 1), 1), 10), 2), 2), 8), 1), 1), 1); // 1280
static const long long H3_dc_x7_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 8), 3), 1), 1), 2); // 48
static const long long H3_dc_z_Volume = tc_vmul(1, 1); // 1

#define H3_dc_USES(X) X(gla) X(sra) X(srl) X(xlact) X(aal) X(d4) X(nze) X(gd2) X(act) X(spread) X(d3) X(d2) X(conf) X(cls) X(nz) X(d0) X(d1) X(gl2) X(tm) X(sur) X(ctxr)

struct H3_dc_T {
  u32 H3_dc_T0[tc_rows(H3_dc_x0_Volume, H3_dc_h0) * 16];
  u32 H3_dc_T1[tc_rows(H3_dc_x1_Volume, H3_dc_h1) * 16];
  u32 H3_dc_T2[tc_rows(H3_dc_x2_Volume, H3_dc_h2) * 16];
  u32 H3_dc_T3[tc_rows(H3_dc_x3_Volume, H3_dc_h3) * 16];
  u32 H3_dc_T4[tc_rows(H3_dc_x4_Volume, H3_dc_h4) * 16];
  u32 H3_dc_T5[tc_rows(H3_dc_x5_Volume, H3_dc_h5) * 16];
  u32 H3_dc_T6[tc_rows(H3_dc_x6_Volume, H3_dc_h6) * 16];
  u32 H3_dc_T7[tc_rows(H3_dc_x7_Volume, H3_dc_h7) * 16];
  u32 H3_dc_Z[H3_dc_z_Volume * 24 * 16];
  u32 H3_dc_G[24 * 8];
  
  /* Total bytes this module's Table() members occupy -- a constant here, since
   * Const mode has already folded every count. */
  static constexpr unsigned long long H3_dc_Size = 0
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_dc_x0_Volume, H3_dc_h0) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_dc_x1_Volume, H3_dc_h1) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_dc_x2_Volume, H3_dc_h2) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_dc_x3_Volume, H3_dc_h3) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_dc_x4_Volume, H3_dc_h4) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_dc_x5_Volume, H3_dc_h5) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_dc_x6_Volume, H3_dc_h6) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(tc_rows(H3_dc_x7_Volume, H3_dc_h7) * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(H3_dc_z_Volume * 24 * 16)
                              + (unsigned long long)sizeof(u32) * (unsigned long long)(24 * 8);
  void H3_dc_Init( void ) {}
  void H3_dc_Quit( void ) {}
};
