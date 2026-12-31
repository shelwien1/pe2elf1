

static const byte H3_ctl_b_fld[3+1]={ 0,1,2,3 };











static const byte H3_ctl_m_fld[3+1]={ 0,1,2,3 };


static const byte H3_ctl_s_fld[3+1]={ 0,1,2,3 };

static const byte H3_ctl_t_fld[3+1]={ 0,1,2,3 };

static const byte H3_ctl_w_fld[3+1]={ 0,1,2,3 };


static const int H3_ctl_rA = (11+0) * (1);
static const int H3_ctl_rB = (0+0) * (1);
static const int H3_ctl_rC = (1023+0) * (1);
static const int H3_ctl_rD = (255+0) * (1);
static const int H3_ctl_rE = (127+0) * (1);
static const int H3_ctl_rH = (255+0) * (1);
static const int H3_ctl_rI = (0+0) * (1);
static const int H3_ctl_rJ = (1023+0) * (1);
static const int H3_ctl_rK = (32+0) * (1);
static const int H3_ctl_rL = (255+0) * (1);
static const int H3_ctl_mwA = (35+0) * (1);
static const int H3_ctl_mwB = (0+0) * (1);
static const int H3_ctl_mwC = (32+0) * (1);
static const int H3_ctl_mwD = (27+0) * (1);
static const int H3_ctl_mwE = (65+0) * (1);
static const int H3_ctl_mwH = (5+0) * (1);
static const int H3_ctl_mwI = (165+0) * (1);
static const int H3_ctl_mwJ = (0+0) * (1);
static const int H3_ctl_mwK = (36+0) * (1);
static const int H3_ctl_mwL = (6+0) * (1);
static const int H3_ctl_ndt = (0+0) * (1);
static const int H3_ctl_kg = (83+0) * (1);
static const int H3_ctl_ke = (8+0) * (1);
static const int H3_ctl_kf = (64+0) * (1);
static const int H3_ctl_sg = (96+0) * (1);
static const int H3_ctl_se = (8+0) * (1);
static const int H3_ctl_bw = (8+0) * (1);
static const int H3_ctl_rT = (0+0) * (1);
static const int H3_ctl_mwT = (0+0) * (1);
static const int H3_ctl_mt = (2+0) * (1);
static const int H3_ctl_rG = (0+0) * (1);
static const int H3_ctl_mwG = (0+0) * (1);
static const int H3_ctl_hA = (10+0) * (1);
static const int H3_ctl_hB = (10+0) * (1);
static const int H3_ctl_hC = (10+0) * (1);
static const int H3_ctl_hD = (10+0) * (1);
static const int H3_ctl_hE = (10+0) * (1);
static const int H3_ctl_hH = (10+0) * (1);
static const int H3_ctl_hI = (10+0) * (1);
static const int H3_ctl_hJ = (10+0) * (1);
static const int H3_ctl_hK = (10+0) * (1);
static const int H3_ctl_hL = (10+0) * (1);
static const int H3_ctl_hS = (10+0) * (1);
static const int H3_ctl_hF = (10+0) * (1);
static const int H3_ctl_hM = (10+0) * (1);
static const int H3_ctl_hT = (10+0) * (1);
static const int H3_ctl_hN = (10+0) * (1);


static const long long H3_ctl_a_Volume = tc_vmul(1, 2); // 2
static const long long H3_ctl_b_Volume = tc_vmul(tc_vmul(1, 4), 3); // 12
static const long long H3_ctl_c_Volume = tc_vmul(1, 2); // 2
static const long long H3_ctl_d_Volume = tc_vmul(1, 2); // 2
static const long long H3_ctl_e_Volume = tc_vmul(1, 2); // 2
static const long long H3_ctl_f_Volume = tc_vmul(1, 1); // 1
static const long long H3_ctl_g_Volume = tc_vmul(1, 1); // 1
static const long long H3_ctl_h_Volume = tc_vmul(1, 2); // 2
static const long long H3_ctl_i_Volume = tc_vmul(1, 1); // 1
static const long long H3_ctl_j_Volume = tc_vmul(1, 2); // 2
static const long long H3_ctl_k_Volume = tc_vmul(1, 2); // 2
static const long long H3_ctl_l_Volume = tc_vmul(1, 1); // 1
static const long long H3_ctl_m_Volume = tc_vmul(1, 4); // 4
static const long long H3_ctl_n_Volume = tc_vmul(1, 1); // 1
static const long long H3_ctl_s_Volume = tc_vmul(1, 4); // 4
static const long long H3_ctl_t_Volume = tc_vmul(1, 4); // 4
static const long long H3_ctl_w_Volume = tc_vmul(1, 4); // 4

#define H3_ctl_USES(X) X(fld) X(p1)

struct H3_ctl_T {
  cm_cnt2 H3_ctl_A[tc_rows(H3_ctl_a_Volume, H3_ctl_hA) * H_ctl_ND];
  cm_cnt2 H3_ctl_B[tc_rows(H3_ctl_b_Volume, H3_ctl_hB) * H_ctl_ND];
  cm_cnt2 H3_ctl_C[tc_rows(H3_ctl_c_Volume, H3_ctl_hC) * H_ctl_ND];
  cm_cnt2 H3_ctl_D[tc_rows(H3_ctl_d_Volume, H3_ctl_hD) * H_ctl_ND];
  cm_cnt2 H3_ctl_E[tc_rows(H3_ctl_e_Volume, H3_ctl_hE) * H_ctl_ND];
  cm_cnt2 H3_ctl_H[tc_rows(H3_ctl_h_Volume, H3_ctl_hH) * H_ctl_ND];
  cm_cnt2 H3_ctl_I[tc_rows(H3_ctl_i_Volume, H3_ctl_hI) * H_ctl_ND];
  cm_cnt2 H3_ctl_J[tc_rows(H3_ctl_j_Volume, H3_ctl_hJ) * H_ctl_ND];
  cm_cnt2 H3_ctl_K[tc_rows(H3_ctl_k_Volume, H3_ctl_hK) * H_ctl_ND];
  cm_cnt2 H3_ctl_L[tc_rows(H3_ctl_l_Volume, H3_ctl_hL) * H_ctl_ND];
  cm_cnt H3_ctl_MT[tc_rows(H3_ctl_t_Volume, H3_ctl_hT) * H_ctl_MND];
  ks_pt H3_ctl_SA[tc_rows(H3_ctl_s_Volume, H3_ctl_hS) * H_ctl_ND * KS_N];
  ks_pt H3_ctl_S[tc_rows(H3_ctl_s_Volume, H3_ctl_hS) * H_ctl_ND * KS_N];
  ks_pt H3_ctl_F[tc_rows(H3_ctl_f_Volume, H3_ctl_hF) * H_ctl_ND * KS_N];
  i32 H3_ctl_W[tc_rows(H3_ctl_m_Volume, H3_ctl_hM) * H_ctl_ND * TC_MIXN];
  i32 H3_ctl_WM[tc_rows(H3_ctl_n_Volume, H3_ctl_hN) * H_ctl_MND * 8];
  i32 H3_ctl_W2[H3_ctl_w_Volume * H_ctl_ND * TC_MIXN];
  i32 H3_ctl_W3[tc_rows(H3_ctl_s_Volume, H3_ctl_hS) * H_ctl_ND * TC_MIXN];
  i32 H3_ctl_WF[H_ctl_ND * 5 * 8];
  cm_cnt H3_ctl_G[H3_ctl_g_Volume * H_ctl_NG];
  
  /* Total bytes this module's Table() members occupy -- a constant here, since
   * Const mode has already folded every count. */
  static constexpr unsigned long long H3_ctl_Size = 0
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ctl_a_Volume, H3_ctl_hA) * H_ctl_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ctl_b_Volume, H3_ctl_hB) * H_ctl_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ctl_c_Volume, H3_ctl_hC) * H_ctl_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ctl_d_Volume, H3_ctl_hD) * H_ctl_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ctl_e_Volume, H3_ctl_hE) * H_ctl_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ctl_h_Volume, H3_ctl_hH) * H_ctl_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ctl_i_Volume, H3_ctl_hI) * H_ctl_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ctl_j_Volume, H3_ctl_hJ) * H_ctl_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ctl_k_Volume, H3_ctl_hK) * H_ctl_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ctl_l_Volume, H3_ctl_hL) * H_ctl_ND)
                              + (unsigned long long)sizeof(cm_cnt) * (unsigned long long)(tc_rows(H3_ctl_t_Volume, H3_ctl_hT) * H_ctl_MND)
                              + (unsigned long long)sizeof(ks_pt) * (unsigned long long)(tc_rows(H3_ctl_s_Volume, H3_ctl_hS) * H_ctl_ND * KS_N)
                              + (unsigned long long)sizeof(ks_pt) * (unsigned long long)(tc_rows(H3_ctl_s_Volume, H3_ctl_hS) * H_ctl_ND * KS_N)
                              + (unsigned long long)sizeof(ks_pt) * (unsigned long long)(tc_rows(H3_ctl_f_Volume, H3_ctl_hF) * H_ctl_ND * KS_N)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_ctl_m_Volume, H3_ctl_hM) * H_ctl_ND * TC_MIXN)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_ctl_n_Volume, H3_ctl_hN) * H_ctl_MND * 8)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(H3_ctl_w_Volume * H_ctl_ND * TC_MIXN)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_ctl_s_Volume, H3_ctl_hS) * H_ctl_ND * TC_MIXN)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(H_ctl_ND * 5 * 8)
                              + (unsigned long long)sizeof(cm_cnt) * (unsigned long long)(H3_ctl_g_Volume * H_ctl_NG);
  void H3_ctl_Init( void ) {}
  void H3_ctl_Quit( void ) {}
};
