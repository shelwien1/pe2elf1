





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
static const int HD_ln = (24+0) * (1);
static const int HD_lo = (26+0) * (1);
static const int HD_lw = (396+0) * (1);


static const long long HD_bx_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 2), 1), 3), 1); // 18
static const long long HD_ow_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 3), 3), 1), 1); // 9
static const long long HD_sx_Volume = tc_vmul(tc_vmul(1, 2), 2); // 4
static const long long HD_wx_Volume = tc_vmul(tc_vmul(tc_vmul(1, 3), 1), 1); // 3

#define HD_USES(X) X(m0) X(m1) X(o) X(l) X(u) X(d) X(h) X(j)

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
