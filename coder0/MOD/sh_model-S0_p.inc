
// Generated into MOD/sh_model-S0_p.inc: the S0 knobs and context masks
// (MakeTables), the row-context builder (MakeIndex).  The SSE cells are a
// Table(), NB per row context: a fixed array member of S0_T in the shipping
// build (NB folded), a pointer allocated in S0_Init() in the tuning build.

static const byte S0_cx[256]={ 0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63,64,65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,80,81,82,83,84,85,86,87,88,89,90,91,92,93,94,95,96,97,98,99,100,101,102,103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,119,120,121,122,123,124,125,126,127,128,129,130,131,132,133,134,135,136,137,138,139,140,141,142,143,144,145,146,147,148,149,150,151,152,153,154,155,156,157,158,159,160,161,162,163,164,165,166,167,168,169,170,171,172,173,174,175,176,177,178,179,180,181,182,183,184,185,186,187,188,189,190,191,192,193,194,195,196,197,198,199,200,201,202,203,204,205,206,207,208,209,210,211,212,213,214,215,216,217,218,219,220,221,222,223,224,225,226,227,228,229,230,231,232,233,234,235,236,237,238,239,240,241,242,243,244,245,246,247,248,249,250,251,252,253,254 };


static const int S0_NB = (5+2) * (1);
static const int S0_LIM = (3034+0) * (1);
static const int S0_T0 = (8191+0) * (1);
static const int S0_UPD = (3+0) * (1);
static const int S0_UPMIN = (1+0) * (1);
static const int S0_wr = (2587+1) * (1);
static const int S0_wr1 = (4095+0) * (1);
static const int S0_wr1b = (10570+1) * (1);
static const int S0_mw = (6840+1) * (1);
static const int S0_K = (47071+0) * (1);
static const int S0_NWk = (42052+1) * (1);
static const int S0_RKinc = (16905+1) * (1);
static const int S0_kStep = (11131+1) * (1);
static const int S0_kMin = (3207275+1) * (1);
static const int S0_kMax = (14484+1) * (1);
static const int S0_M1_k = (220772+1) * (1);
static const int S0_M2_k = (5831+1) * (1);
static const int S0_G2_k = (30+0) * (1);
static const int S0_G3_k = (98309+0) * (1);
static const int S0_G4_k = (86+0) * (1);
static const int S0_NWm = (180382+1) * (1);
static const int S0_MWinc = (0+1) * (1);
static const int S0_mwStep = (199912+1) * (1);
static const int S0_mwMin = (248+1) * (1);
static const int S0_mwMax = (32767+1) * (1);
static const int S0_M1_m = (360447+1) * (1);
static const int S0_M2_m = (3857+1) * (1);
static const int S0_G2_m = (34+0) * (1);
static const int S0_G3_m = (262144+0) * (1);
static const int S0_G4_m = (131490+0) * (1);
static const int S0_mwXlo = (36+0) * (1);
static const int S0_mwXhi = (13410+0) * (1);
static const int S0_mwP0 = (15584+1) * (1);
static const int S0_M1_u = (327678+0) * (1);
static const int S0_M2_u = (5+0) * (1);
static const int S0_M2_x = (264+0) * (1);
static const int S0_NWu = (621124+0) * (1);
static const int S0_RUinc = (132834+0) * (1);
static const int S0_uStep = (89397+0) * (1);
static const int S0_uMin = (13+0) * (1);
static const int S0_uMax = (6401414+0) * (1);
static const int S0_vMin = (54+0) * (1);
static const int S0_vMax = (8388607+0) * (1);
static const int S0_G2_u = (106+0) * (1);
static const int S0_G3_u = (262144+0) * (1);
static const int S0_G4_u = (21+0) * (1);
static const int S0_R0_u = (10+0) * (1);
static const int S0_M1_v = (203895+0) * (1);
static const int S0_M2_v = (63+0) * (1);
static const int S0_NWv = (558678+0) * (1);
static const int S0_RVinc = (689057+0) * (1);
static const int S0_vStep = (65535+0) * (1);
static const int S0_G2_v = (9+0) * (1);
static const int S0_G3_v = (6+0) * (1);
static const int S0_G4_v = (75+0) * (1);
static const int S0_R0_v = (240+0) * (1);
static const int S0_UVH = (1232+0) * (1);
static const int S0_CXW = (890+0) * (1);
static const int S0_XHW = (1129+0) * (1);
static const int S0_UVDET = (351+0) * (1);
static const int S0_XHC = (6341+0) * (1);
static const int S0_leak1 = (61940+1) * (1);
static const int S0_leak2 = (73+1) * (1);
static const int S0_stP_min = (15999+1) * (1);
static const int S0_AGAu = (3263+0) * (1);
static const int S0_AGAv = (49+0) * (1);
static const int S0_AGAm = (2236+0) * (1);
static const int S0_AGAk = (1+0) * (1);
static const int S0_AGB = (121+0) * (1);
static const int S0_AGBuv = (25+0) * (1);
static const int S0_E2E = (114+0) * (1);
static const int S0_E2Euv = (362+0) * (1);
static const int S0_SURPA = (0+0) * (1);
static const int S0_SURPB = (0+0) * (1);
static const int S0_PC0 = (0+0) * (1);
static const int S0_PC1 = (0+0) * (1);
static const int S0_EP0U = (5735+0) * (1);
static const int S0_EP0V = (4915+0) * (1);
static const int S0_EP0M = (114688+0) * (1);
static const int S0_EP0K = (524+0) * (1);
static const int S0_EQU = (2246+0) * (1);
static const int S0_EQV = (1498+0) * (1);
static const int S0_EQM = (428+0) * (1);
static const int S0_EQK = (22+0) * (1);
static const int S0_EKSC = (1280+0) * (1);
static const int S0_RK0 = (2525+0) * (1);
static const int S0_RKQ = (3+0) * (1);
static const int S0_RM0 = (114688+0) * (1);
static const int S0_RMQ = (428+0) * (1);
static const int S0_RKR = (0+0) * (1);
static const int S0_RKS = (588+0) * (1);
static const int S0_RMS = (523+0) * (1);
static const int S0_RGR = (216+0) * (1);
static const int S0_RMR = (0+0) * (1);
static const int S0_RKL = (0+0) * (1);
static const int S0_ZRRM = (0+0) * (1);
static const int S0_ZRRK = (0+0) * (1);
static const int S0_ZRAG = (0+0) * (1);



// Row context of the SSE stage: c1 = the last byte, cxt = the bit-tree node
// (1..255).  One row of NB cells per context, starting at cell
// S0_MakeCx(c1, cxt) * CP_S0::NB.
static uint S0_MakeCx( uint c1, uint cxt ) {
  int Cx;

  Cx = 0;
  Cx = (Cx*255) + S0_cx[(cxt)<1?1:((cxt)>255?255:(cxt))]; // 00000000
  return uint(Cx);
}

