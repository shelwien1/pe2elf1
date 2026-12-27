



static const byte HD_u0_nr[15+1]={ 0,0,1,1,2,2,2,3,3,3,3,3,3,3,3,3 };
static const byte HD_u0_un[12+1]={ 0,1,1,2,2,2,3,4,4,4,4,4,4 };

static const byte HD_u1_un[12+1]={ 0,1,2,2,2,3,4,4,5,5,6,6,6 };

static const byte HD_u2_tj[19+1]={ 0,1,1,1,1,1,1,1,1,2,2,2,2,2,3,3,3,4,5,5 };

static const byte HD_u3_lv[5+1]={ 0,0,1,2,3,3 };
static const byte HD_u3_cc[3+1]={ 0,1,2,3 };

static const byte HD_u4_sm[15+1]={ 0,1,2,3,3,4,4,5,5,5,5,5,5,5,5,5 };
static const byte HD_u4_cc[3+1]={ 0,1,2,3 };
static const byte HD_u4_un[12+1]={ 0,1,1,2,2,3,3,3,4,4,4,4,4 };
static const byte HD_u4_tj[19+1]={ 0,1,1,1,1,1,1,2,3,3,3,4,4,4,4,5,5,5,5,5 };


static const byte HD_ux_lv[5+1]={ 0,0,1,1,2,3 };



static const int HD_w0 = (120+0) * (100);
static const int HD_w1 = (102+0) * (100);
static const int HD_w2 = (108+0) * (100);
static const int HD_w3 = (33+0) * (100);
static const int HD_w4 = (403+0) * (100);
static const int HD_w5 = (355+0) * (100);
static const int HD_w6 = (137+0) * (100);
static const int HD_ra = (356+0) * (1);
static const int HD_rb = (255+0) * (1);
static const int HD_rd = (271+0) * (1);
static const int HD_lb = (49+0) * (1);
static const int HD_lm = (41+0) * (1);
static const int HD_cb = (0+0) * (1);
static const int HD_pa = (104+0) * (500);
static const int HD_pb = (13+0) * (100);
static const int HD_pc = (1+0) * (100);
static const int HD_s0 = (197+0) * (100);
static const int HD_s1 = (134+0) * (100);
static const int HD_s2 = (196+0) * (100);
static const int HD_s3 = (232+0) * (100);
static const int HD_s4 = (101+0) * (100);
static const int HD_sa = (376+0) * (1);
static const int HD_sb = (72+0) * (1);
static const int HD_sd = (255+0) * (1);
static const int HD_ls = (874+0) * (1);
static const int HD_cs = (1+0) * (1);
static const int HD_t0 = (127+0) * (100);
static const int HD_t1 = (208+0) * (100);
static const int HD_t2 = (127+0) * (100);
static const int HD_t3 = (138+0) * (100);
static const int HD_t4 = (108+0) * (100);
static const int HD_ta = (140+0) * (1);
static const int HD_tb = (35+0) * (1);
static const int HD_td = (86+0) * (1);
static const int HD_lt = (62+0) * (1);
static const int HD_ct = (0+0) * (1);
static const int HD_ln = (24+0) * (1);
static const int HD_lo = (26+0) * (1);
static const int HD_lw = (396+0) * (1);


static const long long HD_bx_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 2), 1), 3), 1); // 18
static const long long HD_ow_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 3), 1), 1); // 9
static const long long HD_sx_Volume = tc_vmul(tc_vmul(1, 2), 2); // 4
static const long long HD_u0_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), 4), 1), 2), 2), 5), 1); // 160
static const long long HD_u1_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 1), 1), 1), 1), 7), 3); // 63
static const long long HD_u2_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 2), 3), 3), 2), 3), 6); // 1944
static const long long HD_u3_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 4), 1), 1), 1), 4), 3), 1); // 48
static const long long HD_u4_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), 2), 1), 6), 4), 5), 6); // 2880
static const long long HD_us_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 1), 3), 2); // 18
static const long long HD_ux_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 1), 2), 1), 4); // 24
static const long long HD_wx_Volume = tc_vmul(tc_vmul(tc_vmul(1, 3), 1), 1); // 3

#define HD_USES(X) X(m0) X(m1) X(o) X(l) X(u) X(d) X(h) X(j) X(lv) X(nr) X(sm) X(cc) X(un) X(tj) X(up) X(sn) X(sp)

struct HD_T {
  Prob HD_OWN[HD_ow_Volume];
  Prob HD_WARP[HD_wx_Volume*12];
  Prob HD_TINT0[HD_u0_Volume];
  Prob HD_TINT1[HD_u1_Volume];
  Prob HD_TINT2[HD_u2_Volume];
  Prob HD_TINT3[HD_u3_Volume];
  Prob HD_TINT4[HD_u4_Volume];
  Prob HD_TINTS[HD_us_Volume];
  
  /* Total bytes this module's Table() members occupy -- a constant here, since
   * Const mode has already folded every count. */
  static constexpr unsigned long long HD_Size = 0
                              + (unsigned long long)sizeof(Prob) * (unsigned long long)(HD_ow_Volume)
                              + (unsigned long long)sizeof(Prob) * (unsigned long long)(HD_wx_Volume*12)
                              + (unsigned long long)sizeof(Prob) * (unsigned long long)(HD_u0_Volume)
                              + (unsigned long long)sizeof(Prob) * (unsigned long long)(HD_u1_Volume)
                              + (unsigned long long)sizeof(Prob) * (unsigned long long)(HD_u2_Volume)
                              + (unsigned long long)sizeof(Prob) * (unsigned long long)(HD_u3_Volume)
                              + (unsigned long long)sizeof(Prob) * (unsigned long long)(HD_u4_Volume)
                              + (unsigned long long)sizeof(Prob) * (unsigned long long)(HD_us_Volume);
  void HD_Init( void ) {}
  void HD_Quit( void ) {}
};
