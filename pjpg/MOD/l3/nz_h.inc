
static const byte H3_nz_a_pred[49+1]={ 0,0,0,0,0,1,1,2,3,3,3,4,4,4,4,4,4,5,6,6,6,6,7,7,7,7,7,7,8,8,8,8,8,9,10,11,11,12,12,12,12,12,12,12,12,13,13,13,13,13 };


static const byte H3_nz_c_lnz[49+1]={ 0,0,0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,1,1,1,1,1,2,2,2,2,2,2,2,2,2,2,3,3,3,4,4,4,4,4,4,5,5,5,5,6,7,7,7,7 };

static const byte H3_nz_d_nal[49+1]={ 0,1,1,2,2,2,3,3,3,3,4,4,4,4,4,4,4,4,5,5,5,5,5,5,5,5,5,5,5,5,6,6,6,7,7,8,9,10,11,11,11,12,13,13,14,15,15,16,16,16 };
static const byte H3_nz_d_nar[49+1]={ 0,1,2,2,3,3,4,4,4,4,5,5,5,5,6,6,6,6,6,6,6,6,7,7,8,8,8,8,8,8,8,9,9,10,10,11,12,13,13,13,14,14,14,14,14,15,15,15,15,15 };

static const byte H3_nz_e_npr[49+1]={ 0,0,0,0,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,2,2,2,2,3,3,3,4,4,4,5,6,7,7,7,7,7,7,8,8,9,9,9,10,10,10,10,10 };

static const byte H3_nz_f_pred[27+1]={ 0,1,2,3,3,4,5,5,5,5,6,6,6,6,6,7,7,7,7,7,7,7,7,7,7,7,7,7 };


static const byte H3_nz_h_pred[27+1]={ 0,0,0,0,0,0,0,1,1,1,1,1,1,1,1,1,1,1,1,1,2,2,3,3,3,3,3,3 };
static const byte H3_nz_h_npr[27+1]={ 0,1,2,2,2,2,2,3,3,3,3,3,3,3,3,3,3,3,4,5,6,6,7,8,9,10,10,11 };

static const byte H3_nz_i_nza[27+1]={ 0,1,1,2,2,3,3,4,4,4,4,5,5,5,5,5,5,5,5,5,6,6,6,6,6,6,6,6 };
static const byte H3_nz_i_nzl[27+1]={ 0,1,1,2,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3 };
static const byte H3_nz_i_npr[27+1]={ 0,1,1,1,1,2,2,2,2,2,2,2,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3 };

static const byte H3_nz_j_lnz[27+1]={ 0,0,1,1,2,2,2,3,4,4,5,6,6,6,6,7,7,7,7,7,8,8,8,8,8,9,9,10 };
static const byte H3_nz_j_pred[27+1]={ 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,1,1,2,3,3,3,3,3,3,3,3 };
static const byte H3_nz_j_npr[27+1]={ 0,0,0,0,0,0,1,1,1,1,1,2,2,2,3,4,4,5,6,7,8,8,8,8,8,8,8,8 };


static const byte H3_nz_l_npr[49+1]={ 0,1,2,3,4,4,4,4,5,5,6,6,6,6,7,8,9,9,10,10,10,11,11,11,12,13,13,13,13,13,14,15,16,16,17,17,18,18,18,19,20,20,20,21,21,21,21,21,21,21 };



static const byte H3_nz_s_pred[49+1]={ 0,1,1,1,2,2,2,2,2,3,3,3,3,4,4,4,4,4,4,4,4,4,4,4,5,5,5,5,5,5,5,6,6,6,6,6,6,6,6,6,6,7,7,8,9,9,9,9,9,9 };


static const byte H3_nz_w_npr[27+1]={ 0,1,1,2,2,2,2,2,2,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3 };


static const int H3_nz_rA = (992+0) * (1);
static const int H3_nz_rB = (632+0) * (1);
static const int H3_nz_rC = (189+0) * (1);
static const int H3_nz_rD = (656+0) * (1);
static const int H3_nz_rE = (1008+0) * (1);
static const int H3_nz_rH = (788+0) * (1);
static const int H3_nz_rI = (912+0) * (1);
static const int H3_nz_rJ = (1008+0) * (1);
static const int H3_nz_rK = (64+0) * (1);
static const int H3_nz_rL = (354+0) * (1);
static const int H3_nz_mwA = (104+0) * (1);
static const int H3_nz_mwB = (128+0) * (1);
static const int H3_nz_mwC = (0+0) * (1);
static const int H3_nz_mwD = (1+0) * (1);
static const int H3_nz_mwE = (17+0) * (1);
static const int H3_nz_mwH = (134+0) * (1);
static const int H3_nz_mwI = (16+0) * (1);
static const int H3_nz_mwJ = (1+0) * (1);
static const int H3_nz_mwK = (5+0) * (1);
static const int H3_nz_mwL = (96+0) * (1);
static const int H3_nz_rS1 = (8+0) * (1);
static const int H3_nz_rS2 = (8+0) * (1);
static const int H3_nz_lr = (15+0) * (1);
static const int H3_nz_lrf = (0+0) * (1);
static const int H3_nz_lrp = (13+0) * (1);
static const int H3_nz_lrfp = (11+0) * (1);
static const int H3_nz_ndt = (0+0) * (1);
static const int H3_nz_lrn = (0+0) * (1);
static const int H3_nz_lfn = (0+0) * (1);
static const int H3_nz_mb = (32+0) * (1);
static const int H3_nz_fa = (0+0) * (1);
static const int H3_nz_bw = (12+0) * (1);
static const int H3_nz_qs = (1+3) * (1);
static const int H3_nz_qf = (56+3) * (1);
static const int H3_nz_rT = (255+0) * (1);
static const int H3_nz_mwT = (0+0) * (1);
static const int H3_nz_mt = (2+0) * (1);
static const int H3_nz_lrm = (0+0) * (1);
static const int H3_nz_mbm = (0+0) * (1);
static const int H3_nz_rG = (0+0) * (1);
static const int H3_nz_mwG = (0+0) * (1);
static const int H3_nz_hA = (7+0) * (1);
static const int H3_nz_hB = (11+0) * (1);
static const int H3_nz_hC = (13+0) * (1);
static const int H3_nz_hD = (13+0) * (1);
static const int H3_nz_hE = (15+0) * (1);
static const int H3_nz_hH = (11+0) * (1);
static const int H3_nz_hI = (12+0) * (1);
static const int H3_nz_hJ = (12+0) * (1);
static const int H3_nz_hK = (2+0) * (1);
static const int H3_nz_hL = (7+0) * (1);
static const int H3_nz_hS = (7+0) * (1);
static const int H3_nz_hF = (5+0) * (1);
static const int H3_nz_hM = (2+0) * (1);
static const int H3_nz_hT = (0+0) * (1);
static const int H3_nz_hN = (0+0) * (1);


static const long long H3_nz_a_Volume = tc_vmul(tc_vmul(1, 14), 1); // 14
static const long long H3_nz_b_Volume = tc_vmul(tc_vmul(tc_vmul(1, (1<<4)), (1<<3)), 1); // 128
static const long long H3_nz_c_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 8), (1<<4)), 1), 1), 1); // 128
static const long long H3_nz_d_Volume = tc_vmul(tc_vmul(tc_vmul(1, 17), 16), 1); // 272
static const long long H3_nz_e_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 11), (1<<3)), 3), 1); // 264
static const long long H3_nz_f_Volume = tc_vmul(tc_vmul(1, 8), 2); // 16
static const long long H3_nz_g_Volume = tc_vmul(1, 1); // 1
static const long long H3_nz_h_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 4), 12), 1), 2), 1); // 96
static const long long H3_nz_i_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 7), 4), 4), 2); // 224
static const long long H3_nz_j_Volume = tc_vmul(tc_vmul(tc_vmul(tc_vmul(1, 11), 4), 9), 2); // 792
static const long long H3_nz_k_Volume = tc_vmul(tc_vmul(1, 2), 2); // 4
static const long long H3_nz_l_Volume = tc_vmul(tc_vmul(1, 22), 2); // 44
static const long long H3_nz_m_Volume = tc_vmul(tc_vmul(1, 2), 2); // 4
static const long long H3_nz_n_Volume = tc_vmul(1, 1); // 1
static const long long H3_nz_s_Volume = tc_vmul(tc_vmul(1, 10), 2); // 20
static const long long H3_nz_t_Volume = tc_vmul(1, 1); // 1
static const long long H3_nz_w_Volume = tc_vmul(tc_vmul(1, 4), 1); // 4

#define H3_nz_USES(X) X(pred) X(nza) X(nzl) X(lnz) X(lact) X(nal) X(nar) X(npr) X(spr) X(hl) X(cls) X(hb)

struct H3_nz_T {
  cm_cnt2 H3_nz_A[tc_rows(H3_nz_a_Volume, H3_nz_hA) * H_nz_ND];
  cm_cnt2 H3_nz_B[tc_rows(H3_nz_b_Volume, H3_nz_hB) * H_nz_ND];
  cm_cnt2 H3_nz_C[tc_rows(H3_nz_c_Volume, H3_nz_hC) * H_nz_ND];
  cm_cnt2 H3_nz_D[tc_rows(H3_nz_d_Volume, H3_nz_hD) * H_nz_ND];
  cm_cnt2 H3_nz_E[tc_rows(H3_nz_e_Volume, H3_nz_hE) * H_nz_ND];
  cm_cnt2 H3_nz_H[tc_rows(H3_nz_h_Volume, H3_nz_hH) * H_nz_ND];
  cm_cnt2 H3_nz_I[tc_rows(H3_nz_i_Volume, H3_nz_hI) * H_nz_ND];
  cm_cnt2 H3_nz_J[tc_rows(H3_nz_j_Volume, H3_nz_hJ) * H_nz_ND];
  cm_cnt2 H3_nz_K[tc_rows(H3_nz_k_Volume, H3_nz_hK) * H_nz_ND];
  cm_cnt2 H3_nz_L[tc_rows(H3_nz_l_Volume, H3_nz_hL) * H_nz_ND];
  cm_cnt H3_nz_MT[tc_rows(H3_nz_t_Volume, H3_nz_hT) * H_nz_MND];
  i16 H3_nz_S[tc_rows(H3_nz_s_Volume, H3_nz_hS) * H_nz_ND * cm_apm_q(H3_nz_qs)];
  u8 H3_nz_SC[tc_rows(H3_nz_s_Volume, H3_nz_hS) * H_nz_ND * cm_apm_q(H3_nz_qs)];
  i16 H3_nz_F[tc_rows(H3_nz_f_Volume, H3_nz_hF) * H_nz_ND * cm_apm_q(H3_nz_qf)];
  u8 H3_nz_FC[tc_rows(H3_nz_f_Volume, H3_nz_hF) * H_nz_ND * cm_apm_q(H3_nz_qf)];
  i32 H3_nz_W[tc_rows(H3_nz_m_Volume, H3_nz_hM) * H_nz_ND * TC_MIXN];
  u8 H3_nz_WC[tc_rows(H3_nz_m_Volume, H3_nz_hM) * H_nz_ND];
  i32 H3_nz_WM[tc_rows(H3_nz_n_Volume, H3_nz_hN) * H_nz_MND * 3];
  u8 H3_nz_WMC[tc_rows(H3_nz_n_Volume, H3_nz_hN) * H_nz_MND];
  i32 H3_nz_W2[H3_nz_w_Volume * H_nz_ND * TC_MIXN];
  u8 H3_nz_W2C[H3_nz_w_Volume * H_nz_ND];
  i32 H3_nz_W3[tc_rows(H3_nz_s_Volume, H3_nz_hS) * H_nz_ND * TC_MIXN];
  u8 H3_nz_W3C[tc_rows(H3_nz_s_Volume, H3_nz_hS) * H_nz_ND];
  i32 H3_nz_WF[H_nz_ND * 5 * 4];
  u8 H3_nz_WFC[H_nz_ND * 5];
  cm_cnt H3_nz_G[H3_nz_g_Volume * H_nz_NG];
  
  /* Total bytes this module's Table() members occupy -- a constant here, since
   * Const mode has already folded every count. */
  static constexpr unsigned long long H3_nz_Size = 0
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_nz_a_Volume, H3_nz_hA) * H_nz_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_nz_b_Volume, H3_nz_hB) * H_nz_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_nz_c_Volume, H3_nz_hC) * H_nz_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_nz_d_Volume, H3_nz_hD) * H_nz_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_nz_e_Volume, H3_nz_hE) * H_nz_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_nz_h_Volume, H3_nz_hH) * H_nz_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_nz_i_Volume, H3_nz_hI) * H_nz_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_nz_j_Volume, H3_nz_hJ) * H_nz_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_nz_k_Volume, H3_nz_hK) * H_nz_ND)
                              + (unsigned long long)sizeof(cm_cnt2) * (unsigned long long)(tc_rows(H3_nz_l_Volume, H3_nz_hL) * H_nz_ND)
                              + (unsigned long long)sizeof(cm_cnt) * (unsigned long long)(tc_rows(H3_nz_t_Volume, H3_nz_hT) * H_nz_MND)
                              + (unsigned long long)sizeof(i16) * (unsigned long long)(tc_rows(H3_nz_s_Volume, H3_nz_hS) * H_nz_ND * cm_apm_q(H3_nz_qs))
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_nz_s_Volume, H3_nz_hS) * H_nz_ND * cm_apm_q(H3_nz_qs))
                              + (unsigned long long)sizeof(i16) * (unsigned long long)(tc_rows(H3_nz_f_Volume, H3_nz_hF) * H_nz_ND * cm_apm_q(H3_nz_qf))
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_nz_f_Volume, H3_nz_hF) * H_nz_ND * cm_apm_q(H3_nz_qf))
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_nz_m_Volume, H3_nz_hM) * H_nz_ND * TC_MIXN)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_nz_m_Volume, H3_nz_hM) * H_nz_ND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_nz_n_Volume, H3_nz_hN) * H_nz_MND * 3)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_nz_n_Volume, H3_nz_hN) * H_nz_MND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(H3_nz_w_Volume * H_nz_ND * TC_MIXN)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(H3_nz_w_Volume * H_nz_ND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(tc_rows(H3_nz_s_Volume, H3_nz_hS) * H_nz_ND * TC_MIXN)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(tc_rows(H3_nz_s_Volume, H3_nz_hS) * H_nz_ND)
                              + (unsigned long long)sizeof(i32) * (unsigned long long)(H_nz_ND * 5 * 4)
                              + (unsigned long long)sizeof(u8) * (unsigned long long)(H_nz_ND * 5)
                              + (unsigned long long)sizeof(cm_cnt) * (unsigned long long)(H3_nz_g_Volume * H_nz_NG);
  void H3_nz_Init( void ) {}
  void H3_nz_Quit( void ) {}
};
