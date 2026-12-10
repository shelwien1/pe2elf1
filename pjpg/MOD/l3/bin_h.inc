




static const byte H3_bin_e_ml[15+1]={ 0,1,2,2,2,3,3,3,3,3,3,3,3,3,3,3 };
static const byte H3_bin_e_nd[16+1]={ 0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,2,3 };

static const byte H3_bin_f_nd[16+1]={ 0,1,1,2,3,3,3,3,3,3,3,3,3,3,3,3,3 };





static const byte H3_bin_k_nd[16+1]={ 0,0,0,0,0,0,0,0,0,0,0,1,2,2,3,4,4 };








static const int H3_bin_rA = (234+0) * (1);
static const int H3_bin_rB = (0+0) * (1);
static const int H3_bin_rC = (984+0) * (1);
static const int H3_bin_rD = (176+0) * (1);
static const int H3_bin_rE = (0+0) * (1);
static const int H3_bin_rH = (944+0) * (1);
static const int H3_bin_rI = (1008+0) * (1);
static const int H3_bin_rJ = (960+0) * (1);
static const int H3_bin_rK = (784+0) * (1);
static const int H3_bin_rL = (768+0) * (1);
static const int H3_bin_mwA = (94+0) * (1);
static const int H3_bin_mwB = (97+0) * (1);
static const int H3_bin_mwC = (4+0) * (1);
static const int H3_bin_mwD = (47+0) * (1);
static const int H3_bin_mwE = (119+0) * (1);
static const int H3_bin_mwH = (50+0) * (1);
static const int H3_bin_mwI = (15+0) * (1);
static const int H3_bin_mwJ = (5+0) * (1);
static const int H3_bin_mwK = (50+0) * (1);
static const int H3_bin_mwL = (3+0) * (1);
static const int H3_bin_rS1 = (5+0) * (1);
static const int H3_bin_rS2 = (8+0) * (1);
static const int H3_bin_lr = (63+0) * (1);
static const int H3_bin_lrf = (15+0) * (1);
static const int H3_bin_ndt = (12+0) * (1);
static const int H3_bin_lrn = (16+0) * (1);
static const int H3_bin_lfn = (31+0) * (1);
static const int H3_bin_mb = (52+0) * (1);
static const int H3_bin_fa = (1+0) * (1);
static const int H3_bin_bw = (12+0) * (1);
static const int H3_bin_qs = (10+3) * (1);
static const int H3_bin_qf = (33+3) * (1);
static const int H3_bin_rT = (0+0) * (1);
static const int H3_bin_mwT = (0+0) * (1);
static const int H3_bin_mt = (0+0) * (1);
static const int H3_bin_lrm = (0+0) * (1);
static const int H3_bin_mbm = (0+0) * (1);
static const int H3_bin_rG = (0+0) * (1);
static const int H3_bin_mwG = (0+0) * (1);
static const int H3_bin_hA = (14+0) * (1);
static const int H3_bin_hB = (14+0) * (1);
static const int H3_bin_hC = (14+0) * (1);
static const int H3_bin_hD = (14+0) * (1);
static const int H3_bin_hE = (14+0) * (1);
static const int H3_bin_hH = (14+0) * (1);
static const int H3_bin_hI = (14+0) * (1);
static const int H3_bin_hJ = (14+0) * (1);
static const int H3_bin_hK = (14+0) * (1);
static const int H3_bin_hL = (14+0) * (1);
static const int H3_bin_hS = (14+0) * (1);
static const int H3_bin_hF = (14+0) * (1);
static const int H3_bin_hM = (14+0) * (1);
static const int H3_bin_hT = (14+0) * (1);
static const int H3_bin_hN = (14+0) * (1);


static const long long H3_bin_a_Volume = tc_vmul(1, (1<<14)); // 16384
static const long long H3_bin_b_Volume = tc_vmul(1, (1<<7)); // 128
static const long long H3_bin_c_Volume = tc_vmul(1, (1<<14)); // 16384
static const long long H3_bin_d_Volume = tc_vmul(1, (1<<8)); // 256
static const long long H3_bin_e_Volume = tc_vmul(tc_vmul(tc_vmul(1, (1<<8)), 4), 4); // 4096
static const long long H3_bin_f_Volume = tc_vmul(tc_vmul(tc_vmul(1, 2), (1<<6)), 4); // 512
static const long long H3_bin_g_Volume = tc_vmul(1, 1); // 1
static const long long H3_bin_h_Volume = tc_vmul(tc_vmul(1, (1<<8)), (1<<8)); // 65536
static const long long H3_bin_i_Volume = tc_vmul(tc_vmul(1, (1<<12)), (1<<2)); // 16384
static const long long H3_bin_j_Volume = tc_vmul(tc_vmul(1, (1<<8)), (1<<5)); // 8192
static const long long H3_bin_k_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, (1<<1)), (1<<3)), (1<<1)), (1<<3)), (1<<3)), 5); // 10240
static const long long H3_bin_l_Volume = tc_vmul(tc_vmul(1, (1<<11)), (1<<6)); // 131072
static const long long H3_bin_m_Volume = tc_vmul(tc_vmul(1, 2), 3); // 6
static const long long H3_bin_n_Volume = tc_vmul(1, 1); // 1
static const long long H3_bin_s_Volume = tc_vmul(tc_vmul(tc_vmul(1, (1<<7)), (1<<3)), 2); // 2048
static const long long H3_bin_t_Volume = tc_vmul(1, 1); // 1
static const long long H3_bin_w_Volume = tc_vmul(tc_vmul(tc_vmul(1, (1<<1)), (1<<2)), 2); // 16

#define H3_bin_USES(X) X(wd) X(c2) X(c3) X(c1) X(mb) X(ml) X(nd) X(b4) X(ab) X(c4) X(c5) X(b2) X(sect) X(col) X(lc) X(c6)

struct H3_bin_T {
  cm_cnt2 H3_bin_A[tc_rows(H3_bin_a_Volume, H3_bin_hA) * H_bin_ND];
  cm_cnt2 H3_bin_B[tc_rows(H3_bin_b_Volume, H3_bin_hB) * H_bin_ND];
  cm_cnt2 H3_bin_C[tc_rows(H3_bin_c_Volume, H3_bin_hC) * H_bin_ND];
  cm_cnt2 H3_bin_D[tc_rows(H3_bin_d_Volume, H3_bin_hD) * H_bin_ND];
  cm_cnt2 H3_bin_E[tc_rows(H3_bin_e_Volume, H3_bin_hE) * H_bin_ND];
  cm_cnt2 H3_bin_H[tc_rows(H3_bin_h_Volume, H3_bin_hH) * H_bin_ND];
  cm_cnt2 H3_bin_I[tc_rows(H3_bin_i_Volume, H3_bin_hI) * H_bin_ND];
  cm_cnt2 H3_bin_J[tc_rows(H3_bin_j_Volume, H3_bin_hJ) * H_bin_ND];
  cm_cnt2 H3_bin_K[tc_rows(H3_bin_k_Volume, H3_bin_hK) * H_bin_ND];
  cm_cnt2 H3_bin_L[tc_rows(H3_bin_l_Volume, H3_bin_hL) * H_bin_ND];
  cm_cnt H3_bin_MT[tc_rows(H3_bin_t_Volume, H3_bin_hT) * H_bin_MND];
  i16 H3_bin_S[tc_rows(H3_bin_s_Volume, H3_bin_hS) * H_bin_ND * cm_apm_q(H3_bin_qs)];
  u8 H3_bin_SC[tc_rows(H3_bin_s_Volume, H3_bin_hS) * H_bin_ND * cm_apm_q(H3_bin_qs)];
  i16 H3_bin_F[tc_rows(H3_bin_f_Volume, H3_bin_hF) * H_bin_ND * cm_apm_q(H3_bin_qf)];
  u8 H3_bin_FC[tc_rows(H3_bin_f_Volume, H3_bin_hF) * H_bin_ND * cm_apm_q(H3_bin_qf)];
  i32 H3_bin_W[tc_rows(H3_bin_m_Volume, H3_bin_hM) * H_bin_ND * TC_MIXN];
  u8 H3_bin_WC[tc_rows(H3_bin_m_Volume, H3_bin_hM) * H_bin_ND];
  i32 H3_bin_WM[tc_rows(H3_bin_n_Volume, H3_bin_hN) * H_bin_MND * 3];
  u8 H3_bin_WMC[tc_rows(H3_bin_n_Volume, H3_bin_hN) * H_bin_MND];
  i32 H3_bin_W2[H3_bin_w_Volume * H_bin_ND * TC_MIXN];
  u8 H3_bin_W2C[H3_bin_w_Volume * H_bin_ND];
  i32 H3_bin_W3[tc_rows(H3_bin_s_Volume, H3_bin_hS) * H_bin_ND * TC_MIXN];
  u8 H3_bin_W3C[tc_rows(H3_bin_s_Volume, H3_bin_hS) * H_bin_ND];
  i32 H3_bin_WF[H_bin_ND * 5 * 4];
  u8 H3_bin_WFC[H_bin_ND * 5];
  cm_cnt H3_bin_G[H3_bin_g_Volume * H_bin_NG];
  
  /* Total bytes this module's Table() members occupy -- a constant here, since
   * Const mode has already folded every count. */
  static constexpr unsigned long long H3_bin_Size = 0
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_bin_a_Volume, H3_bin_hA) * H_bin_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_bin_b_Volume, H3_bin_hB) * H_bin_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_bin_c_Volume, H3_bin_hC) * H_bin_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_bin_d_Volume, H3_bin_hD) * H_bin_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_bin_e_Volume, H3_bin_hE) * H_bin_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_bin_h_Volume, H3_bin_hH) * H_bin_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_bin_i_Volume, H3_bin_hI) * H_bin_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_bin_j_Volume, H3_bin_hJ) * H_bin_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_bin_k_Volume, H3_bin_hK) * H_bin_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_bin_l_Volume, H3_bin_hL) * H_bin_ND)
                              + (unsigned long long)sizeof(cm_cnt) * (unsigned long long)(tc_rows(H3_bin_t_Volume, H3_bin_hT) * H_bin_MND)
                              + (unsigned long long)sizeof(i16) * (unsigned long long)(tc_rows(H3_bin_s_Volume, H3_bin_hS) * H_bin_ND * cm_apm_q(H3_bin_qs))
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_bin_s_Volume, H3_bin_hS) * H_bin_ND * cm_apm_q(H3_bin_qs))
                              + (unsigned long long)sizeof(i16) * (unsigned long long)(tc_rows(H3_bin_f_Volume, H3_bin_hF) * H_bin_ND * cm_apm_q(H3_bin_qf))
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_bin_f_Volume, H3_bin_hF) * H_bin_ND * cm_apm_q(H3_bin_qf))
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_bin_m_Volume, H3_bin_hM) * H_bin_ND * TC_MIXN)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_bin_m_Volume, H3_bin_hM) * H_bin_ND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_bin_n_Volume, H3_bin_hN) * H_bin_MND * 3)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_bin_n_Volume, H3_bin_hN) * H_bin_MND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(H3_bin_w_Volume * H_bin_ND * TC_MIXN)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(H3_bin_w_Volume * H_bin_ND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_bin_s_Volume, H3_bin_hS) * H_bin_ND * TC_MIXN)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_bin_s_Volume, H3_bin_hS) * H_bin_ND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(H_bin_ND * 5 * 4)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(H_bin_ND * 5)
                              + (unsigned long long)sizeof(cm_cnt) * (unsigned long long)(H3_bin_g_Volume * H_bin_NG);
  void H3_bin_Init( void ) {}
  void H3_bin_Quit( void ) {}
};
