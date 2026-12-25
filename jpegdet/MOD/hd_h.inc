



static const byte HD_wx_d[12+1]={ 0,1,1,2,2,2,2,3,3,3,3,3,3 };


static const int HD_w0 = (40+0) * (100);
static const int HD_w1 = (120+0) * (100);
static const int HD_w2 = (160+0) * (100);
static const int HD_w3 = (160+0) * (100);
static const int HD_w4 = (400+0) * (100);
static const int HD_w5 = (400+0) * (100);
static const int HD_w6 = (300+0) * (100);
static const int HD_ra = (40+0) * (1);
static const int HD_rb = (6+0) * (1);
static const int HD_rd = (16+0) * (1);
static const int HD_lb = (60+0) * (1);
static const int HD_lm = (250+0) * (1);
static const int HD_cb = (4+0) * (1);
static const int HD_pa = (80+0) * (500);
static const int HD_pb = (16+0) * (100);
static const int HD_pc = (40+0) * (100);
static const int HD_s0 = (140+0) * (100);
static const int HD_s1 = (140+0) * (100);
static const int HD_s2 = (140+0) * (100);
static const int HD_s3 = (140+0) * (100);
static const int HD_s4 = (100+0) * (100);
static const int HD_sa = (40+0) * (1);
static const int HD_sb = (6+0) * (1);
static const int HD_sd = (16+0) * (1);
static const int HD_ls = (60+0) * (1);
static const int HD_cs = (4+0) * (1);
static const int HD_ln = (30+0) * (1);
static const int HD_lo = (60+0) * (1);
static const int HD_lw = (60+0) * (1);


static const long long HD_bx_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 3), 3), 1), 1); // 27
static const long long HD_ow_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 3), 3), 3); // 81
static const long long HD_sx_Volume = tc_vmul(tc_vmul(1, 1), 1); // 1
static const long long HD_wx_Volume = tc_vmul(tc_vmul(tc_vmul(1, 4), 1), 1); // 4

#define HD_USES(X) X(m0) X(m1) X(m2) X(l) X(u) X(c) X(r) X(d)

struct HD_T {
  Prob HD_OWN[HD_ow_Volume];
  Prob HD_WARP[HD_wx_Volume*12];
  
  /* Total bytes this module's Table() members occupy -- a constant here, since
   * Const mode has already folded every count. */
  static constexpr unsigned long long HD_Size = 0
                              + (unsigned long long)sizeof(Prob) * (unsigned long long)(HD_ow_Volume)
                              + (unsigned long long)sizeof(Prob) * (unsigned long long)(HD_wx_Volume*12);
  void HD_Init( void ) {}
  void HD_Quit( void ) {}
};
