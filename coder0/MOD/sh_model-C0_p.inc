
// Generated into MOD/sh_model-C0_p.inc: the C0 knobs and context masks
// (MakeTables), the cell-context builder (MakeIndex).  The order-1 cells
// are a Table(), one per context: a fixed array member of C0_T in the
// shipping build, a pointer allocated in C0_Init() in the tuning build.

static const byte C0_cx[256]={ 0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63,64,65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,80,81,82,83,84,85,86,87,88,89,90,91,92,93,94,95,96,97,98,99,100,101,102,103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,119,120,121,122,123,124,125,126,127,128,129,130,131,132,133,134,135,136,137,138,139,140,141,142,143,144,145,146,147,148,149,150,151,152,153,154,155,156,157,158,159,160,161,162,163,164,165,166,167,168,169,170,171,172,173,174,175,176,177,178,179,180,181,182,183,184,185,186,187,188,189,190,191,192,193,194,195,196,197,198,199,200,201,202,203,204,205,206,207,208,209,210,211,212,213,214,215,216,217,218,219,220,221,222,223,224,225,226,227,228,229,230,231,232,233,234,235,236,237,238,239,240,241,242,243,244,245,246,247,248,249,250,251,252,253,254 };


static const int C0_mwMax = (32767+1) * (1);
static const int C0_G3_m = (262144+0) * (1);
static const int C0_P0 = (7680+1) * (1);
static const int C0_P1 = (2743+0) * (1);
static const int C0_wr = (9936+1) * (1);
static const int C0_wr1 = (3840+0) * (1);
static const int C0_wr1b = (16383+1) * (1);
static const int C0_mw = (1764+1) * (1);
static const int C0_K = (31235+0) * (1);
static const int C0_NWk = (206080+1) * (1);
static const int C0_RKinc = (6433+1) * (1);
static const int C0_kStep = (524287+1) * (1);
static const int C0_kMin = (2230531+1) * (1);
static const int C0_kMax = (7447+1) * (1);
static const int C0_NWm = (389405+1) * (1);
static const int C0_MWinc = (1600+1) * (1);
static const int C0_mwStep = (224976+1) * (1);
static const int C0_mwMin = (0+1) * (1);
static const int C0_M1_m = (261888+1) * (1);
static const int C0_M2_m = (877+1) * (1);
static const int C0_M1_k = (227229+1) * (1);
static const int C0_M2_k = (168+1) * (1);
static const int C0_G2_m = (6671+0) * (1);
static const int C0_G2_k = (2607+0) * (1);
static const int C0_stP_min = (15559+1) * (1);
static const int C0_leak1 = (40610+1) * (1);
static const int C0_leak2 = (63235+1) * (1);
static const int C0_mwP0 = (16147+1) * (1);
static const int C0_G3_k = (74503+0) * (1);
static const int C0_G4_m = (131490+0) * (1);
static const int C0_G4_k = (72203+0) * (1);
static const int C0_M1_u = (195840+0) * (1);
static const int C0_M2_u = (683+0) * (1);
static const int C0_M2_x = (1734+0) * (1);
static const int C0_NWu = (601186+0) * (1);
static const int C0_RUinc = (78033+0) * (1);
static const int C0_uStep = (494987+0) * (1);
static const int C0_uMin = (146+0) * (1);
static const int C0_uMax = (2815744+0) * (1);
static const int C0_vMin = (909+0) * (1);
static const int C0_vMax = (3328032+0) * (1);
static const int C0_G2_u = (0+0) * (1);
static const int C0_G3_u = (262144+0) * (1);
static const int C0_G4_u = (66+0) * (1);
static const int C0_R0_u = (237+0) * (1);
static const int C0_M1_v = (168851+0) * (1);
static const int C0_M2_v = (19+0) * (1);
static const int C0_NWv = (414731+0) * (1);
static const int C0_RVinc = (85368+0) * (1);
static const int C0_vStep = (66570+0) * (1);
static const int C0_G2_v = (1+0) * (1);
static const int C0_G3_v = (262144+0) * (1);
static const int C0_G4_v = (2047+0) * (1);
static const int C0_R0_v = (0+0) * (1);
static const int C0_UVH = (2558+0) * (1);
static const int C0_CXW = (1174+0) * (1);
static const int C0_XHW = (920+0) * (1);
static const int C0_UVDET = (118+0) * (1);
static const int C0_XHC = (0+0) * (1);
static const int C0_mwXlo = (263+0) * (1);
static const int C0_mwXhi = (13440+0) * (1);
static const int C0_AGAu = (200+0) * (1);
static const int C0_AGAv = (3584+0) * (1);
static const int C0_AGAm = (1028+0) * (1);
static const int C0_AGAk = (1076+0) * (1);
static const int C0_AGB = (111+0) * (1);
static const int C0_AGBuv = (960+0) * (1);
static const int C0_E2E = (194+0) * (1);
static const int C0_E2Euv = (150+0) * (1);
static const int C0_SURPA = (0+0) * (1);
static const int C0_SURPB = (0+0) * (1);
static const int C0_PC0 = (0+0) * (1);
static const int C0_PC1 = (0+0) * (1);
static const int C0_EP0U = (19830+0) * (1);
static const int C0_EP0V = (22255+0) * (1);
static const int C0_EP0M = (69632+0) * (1);
static const int C0_EP0K = (186+0) * (1);
static const int C0_EQU = (37664+0) * (1);
static const int C0_EQV = (3+0) * (1);
static const int C0_EQM = (107+0) * (1);
static const int C0_EQK = (1+0) * (1);
static const int C0_EKSC = (840+0) * (1);
static const int C0_ZRRM = (36+0) * (1);
static const int C0_ZRRK = (447+0) * (1);
static const int C0_ZRAG = (9+0) * (1);
static const int C0_ZOL = (0+0) * (1);
static const int C0_ZOK = (0+0) * (1);
static const int C0_ZOE = (0+0) * (1);



static uint C0_MakeCx( uint c2, uint c1, uint cxt ) {
  int Cx;

  Cx = 0;
  Cx = (Cx<<8) + (((c2)&255)); // 11111111
  Cx = (Cx<<8) + (((c1)&255)); // 11111111
  Cx = (Cx*255) + C0_cx[(cxt)<1?1:((cxt)>255?255:(cxt))]; // 00000000
  return uint(Cx);
}

