
static const byte H3_ne_a_nz[27+1]={ 0,1,2,3,4,5,6,6,7,7,7,8,8,8,8,9,9,9,9,9,10,10,10,10,10,10,10,11 };
static const byte H3_ne_a_nbc[7+1]={ 0,1,2,3,4,5,6,7 };

static const byte H3_ne_b_npred[7+1]={ 0,1,2,3,4,5,6,7 };

static const byte H3_ne_c_nbc[7+1]={ 0,1,2,3,4,5,6,7 };
static const byte H3_ne_c_npred[7+1]={ 0,1,2,3,4,5,6,7 };

static const byte H3_ne_d_nzt[7+1]={ 0,1,2,3,4,5,6,7 };
static const byte H3_ne_d_nz[27+1]={ 0,1,2,3,4,5,6,6,7,7,7,8,8,8,8,9,9,9,9,9,10,10,10,10,10,10,10,11 };

static const byte H3_ne_e_npred[7+1]={ 0,1,2,3,4,5,6,7 };

static const byte H3_ne_f_npred[3+1]={ 0,1,2,3 };


static const byte H3_ne_h_nbc[7+1]={ 0,1,2,3,4,5,6,7 };
static const byte H3_ne_h_nzt[7+1]={ 0,1,2,3,4,5,6,7 };

static const byte H3_ne_i_nz[49+1]={ 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49 };

static const byte H3_ne_j_npred[7+1]={ 0,1,2,3,4,5,6,7 };
static const byte H3_ne_j_nzt[7+1]={ 0,1,2,3,4,5,6,7 };

static const byte H3_ne_k_nbc[7+1]={ 0,1,2,3,4,5,6,7 };

static const byte H3_ne_l_nz[27+1]={ 0,1,2,3,4,5,6,6,7,7,7,8,8,8,8,9,9,9,9,9,10,10,10,10,10,10,10,11 };



static const byte H3_ne_s_npred[7+1]={ 0,1,2,3,4,5,6,7 };


static const byte H3_ne_w_nbc[7+1]={ 0,1,2,3,4,5,6,7 };


static const int H3_ne_rA = (255+0) * (1);
static const int H3_ne_rB = (255+0) * (1);
static const int H3_ne_rC = (255+0) * (1);
static const int H3_ne_rD = (255+0) * (1);
static const int H3_ne_rE = (255+0) * (1);
static const int H3_ne_rH = (255+0) * (1);
static const int H3_ne_rI = (255+0) * (1);
static const int H3_ne_rJ = (255+0) * (1);
static const int H3_ne_rK = (255+0) * (1);
static const int H3_ne_rL = (255+0) * (1);
static const int H3_ne_mwA = (0+0) * (1);
static const int H3_ne_mwB = (0+0) * (1);
static const int H3_ne_mwC = (0+0) * (1);
static const int H3_ne_mwD = (0+0) * (1);
static const int H3_ne_mwE = (0+0) * (1);
static const int H3_ne_mwH = (0+0) * (1);
static const int H3_ne_mwI = (0+0) * (1);
static const int H3_ne_mwJ = (0+0) * (1);
static const int H3_ne_mwK = (0+0) * (1);
static const int H3_ne_mwL = (0+0) * (1);
static const int H3_ne_rS1 = (8+0) * (1);
static const int H3_ne_rS2 = (8+0) * (1);
static const int H3_ne_lr = (15+0) * (1);
static const int H3_ne_mb = (32+0) * (1);
static const int H3_ne_bw = (12+0) * (1);
static const int H3_ne_qs = (30+3) * (1);
static const int H3_ne_qf = (16+3) * (1);
static const int H3_ne_rT = (255+0) * (1);
static const int H3_ne_mwT = (0+0) * (1);
static const int H3_ne_mt = (2+0) * (1);
static const int H3_ne_lrm = (0+0) * (1);
static const int H3_ne_mbm = (0+0) * (1);
static const int H3_ne_rG = (0+0) * (1);
static const int H3_ne_mwG = (0+0) * (1);
static const int H3_ne_hA = (10+0) * (1);
static const int H3_ne_hB = (9+0) * (1);
static const int H3_ne_hC = (8+0) * (1);
static const int H3_ne_hD = (9+0) * (1);
static const int H3_ne_hE = (9+0) * (1);
static const int H3_ne_hH = (10+0) * (1);
static const int H3_ne_hI = (8+0) * (1);
static const int H3_ne_hJ = (9+0) * (1);
static const int H3_ne_hK = (10+0) * (1);
static const int H3_ne_hL = (10+0) * (1);
static const int H3_ne_hS = (5+0) * (1);
static const int H3_ne_hF = (3+0) * (1);
static const int H3_ne_hM = (2+0) * (1);
static const int H3_ne_hT = (0+0) * (1);
static const int H3_ne_hN = (0+0) * (1);


static const long long H3_ne_a_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), 12), 8), 2), 2); // 768
static const long long H3_ne_b_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), 8), (1<<4)), 2); // 512
static const long long H3_ne_c_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), 8), 8), 2); // 256
static const long long H3_ne_d_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), 8), 12), 2); // 384
static const long long H3_ne_e_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), (1<<4)), 8), 2); // 512
static const long long H3_ne_f_Volume = tc_vmul(tc_vmul(1, 2), 4); // 8
static const long long H3_ne_g_Volume = tc_vmul(1, 1); // 1
static const long long H3_ne_h_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), 8), 8), 2), 2); // 512
static const long long H3_ne_i_Volume = tc_vmul(tc_vmul(tc_vmul(1, 2), 50), 2); // 200
static const long long H3_ne_j_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), 8), 8), 2); // 256
static const long long H3_ne_k_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), (1<<4)), 8), 2); // 512
static const long long H3_ne_l_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 2), (1<<4)), 12), 2); // 768
static const long long H3_ne_m_Volume = tc_vmul(tc_vmul(1, 2), 2); // 4
static const long long H3_ne_n_Volume = tc_vmul(1, 1); // 1
static const long long H3_ne_s_Volume = tc_vmul(tc_vmul(tc_vmul(1, 2), 8), 2); // 32
static const long long H3_ne_t_Volume = tc_vmul(1, 1); // 1
static const long long H3_ne_w_Volume = tc_vmul(tc_vmul(tc_vmul(1, 2), 8), 2); // 32

#define H3_ne_USES(X) X(edge) X(nz) X(nbc) X(hn) X(cls) X(npred) X(spred) X(nzt) X(act)

struct H3_ne_T {
  cm_cnt2 H3_ne_A[tc_rows(H3_ne_a_Volume, H3_ne_hA) * H_ne_ND];
  cm_cnt2 H3_ne_B[tc_rows(H3_ne_b_Volume, H3_ne_hB) * H_ne_ND];
  cm_cnt2 H3_ne_C[tc_rows(H3_ne_c_Volume, H3_ne_hC) * H_ne_ND];
  cm_cnt2 H3_ne_D[tc_rows(H3_ne_d_Volume, H3_ne_hD) * H_ne_ND];
  cm_cnt2 H3_ne_E[tc_rows(H3_ne_e_Volume, H3_ne_hE) * H_ne_ND];
  cm_cnt2 H3_ne_H[tc_rows(H3_ne_h_Volume, H3_ne_hH) * H_ne_ND];
  cm_cnt2 H3_ne_I[tc_rows(H3_ne_i_Volume, H3_ne_hI) * H_ne_ND];
  cm_cnt2 H3_ne_J[tc_rows(H3_ne_j_Volume, H3_ne_hJ) * H_ne_ND];
  cm_cnt2 H3_ne_K[tc_rows(H3_ne_k_Volume, H3_ne_hK) * H_ne_ND];
  cm_cnt2 H3_ne_L[tc_rows(H3_ne_l_Volume, H3_ne_hL) * H_ne_ND];
  cm_cnt H3_ne_MT[tc_rows(H3_ne_t_Volume, H3_ne_hT) * H_ne_MND];
  i16 H3_ne_S[tc_rows(H3_ne_s_Volume, H3_ne_hS) * H_ne_ND * cm_apm_q(H3_ne_qs)];
  u8 H3_ne_SC[tc_rows(H3_ne_s_Volume, H3_ne_hS) * H_ne_ND * cm_apm_q(H3_ne_qs)];
  i16 H3_ne_F[tc_rows(H3_ne_f_Volume, H3_ne_hF) * H_ne_ND * cm_apm_q(H3_ne_qf)];
  u8 H3_ne_FC[tc_rows(H3_ne_f_Volume, H3_ne_hF) * H_ne_ND * cm_apm_q(H3_ne_qf)];
  i32 H3_ne_W[tc_rows(H3_ne_m_Volume, H3_ne_hM) * H_ne_ND * TC_MIXN];
  u8 H3_ne_WC[tc_rows(H3_ne_m_Volume, H3_ne_hM) * H_ne_ND];
  i32 H3_ne_WM[tc_rows(H3_ne_n_Volume, H3_ne_hN) * H_ne_MND * 3];
  u8 H3_ne_WMC[tc_rows(H3_ne_n_Volume, H3_ne_hN) * H_ne_MND];
  i32 H3_ne_W2[H3_ne_w_Volume * H_ne_ND * TC_MIXN];
  u8 H3_ne_W2C[H3_ne_w_Volume * H_ne_ND];
  i32 H3_ne_W3[tc_rows(H3_ne_s_Volume, H3_ne_hS) * H_ne_ND * TC_MIXN];
  u8 H3_ne_W3C[tc_rows(H3_ne_s_Volume, H3_ne_hS) * H_ne_ND];
  i32 H3_ne_WF[H_ne_ND * 5 * 4];
  u8 H3_ne_WFC[H_ne_ND * 5];
  cm_cnt H3_ne_G[H3_ne_g_Volume * H_ne_NG];
  
  /* Total bytes this module's Table() members occupy -- a constant here, since
   * Const mode has already folded every count. */
  static constexpr unsigned long long H3_ne_Size = 0
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ne_a_Volume, H3_ne_hA) * H_ne_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ne_b_Volume, H3_ne_hB) * H_ne_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ne_c_Volume, H3_ne_hC) * H_ne_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ne_d_Volume, H3_ne_hD) * H_ne_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ne_e_Volume, H3_ne_hE) * H_ne_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ne_h_Volume, H3_ne_hH) * H_ne_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ne_i_Volume, H3_ne_hI) * H_ne_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ne_j_Volume, H3_ne_hJ) * H_ne_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ne_k_Volume, H3_ne_hK) * H_ne_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_ne_l_Volume, H3_ne_hL) * H_ne_ND)
                              + (unsigned long long)sizeof(cm_cnt) * (unsigned long long)(tc_rows(H3_ne_t_Volume, H3_ne_hT) * H_ne_MND)
                              + (unsigned long long)sizeof(i16) * (unsigned long long)(tc_rows(H3_ne_s_Volume, H3_ne_hS) * H_ne_ND * cm_apm_q(H3_ne_qs))
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_ne_s_Volume, H3_ne_hS) * H_ne_ND * cm_apm_q(H3_ne_qs))
                              + (unsigned long long)sizeof(i16) * (unsigned long long)(tc_rows(H3_ne_f_Volume, H3_ne_hF) * H_ne_ND * cm_apm_q(H3_ne_qf))
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_ne_f_Volume, H3_ne_hF) * H_ne_ND * cm_apm_q(H3_ne_qf))
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_ne_m_Volume, H3_ne_hM) * H_ne_ND * TC_MIXN)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_ne_m_Volume, H3_ne_hM) * H_ne_ND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_ne_n_Volume, H3_ne_hN) * H_ne_MND * 3)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_ne_n_Volume, H3_ne_hN) * H_ne_MND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(H3_ne_w_Volume * H_ne_ND * TC_MIXN)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(H3_ne_w_Volume * H_ne_ND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_ne_s_Volume, H3_ne_hS) * H_ne_ND * TC_MIXN)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_ne_s_Volume, H3_ne_hS) * H_ne_ND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(H_ne_ND * 5 * 4)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(H_ne_ND * 5)
                              + (unsigned long long)sizeof(cm_cnt) * (unsigned long long)(H3_ne_g_Volume * H_ne_NG);
  void H3_ne_Init( void ) {}
  void H3_ne_Quit( void ) {}
};
