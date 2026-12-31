
// Generated into MOD/sh_model-S2_p.inc: the S2 knobs and context masks
// (MakeTables), the row-context builder (MakeIndex).  No Table(): mixstage.inc
// allocates the rows.

static const byte S2_cx[256]={ 0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63,64,65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,80,81,82,83,84,85,86,87,88,89,90,91,92,93,94,95,96,97,98,99,100,101,102,103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,119,120,121,122,123,124,125,126,127,128,129,130,131,132,133,134,135,136,137,138,139,140,141,142,143,144,145,146,147,148,149,150,151,152,153,154,155,156,157,158,159,160,161,162,163,164,165,166,167,168,169,170,171,172,173,174,175,176,177,178,179,180,181,182,183,184,185,186,187,188,189,190,191,192,193,194,195,196,197,198,199,200,201,202,203,204,205,206,207,208,209,210,211,212,213,214,215,216,217,218,219,220,221,222,223,224,225,226,227,228,229,230,231,232,233,234,235,236,237,238,239,240,241,242,243,244,245,246,247,248,249,250,251,252,253,254 };


static const int S2_NBa = (3+2) * (1);
static const int S2_NBb = (3+2) * (1);
static const int S2_LIMa = (1792+0) * (1);
static const int S2_LIMb = (1984+0) * (1);
static const int S2_VA = (575+0) * (1);
static const int S2_VB = (710+0) * (1);
static const int S2_T0 = (8191+0) * (1);
static const int S2_UPMIN = (1+0) * (1);
static const int S2_GSKIP = (32+0) * (1);
static const int S2_wr = (5494+1) * (1);
static const int S2_wr1b = (8258+1) * (1);
static const int S2_wr1 = (4095+0) * (1);
static const int S2_leak1 = (61940+1) * (1);
static const int S2_M1_u = (327678+0) * (1);
static const int S2_M2_u = (5+0) * (1);
static const int S2_NWu = (1145197+0) * (1);
static const int S2_RUinc = (8302+0) * (1);
static const int S2_uStep = (114539+0) * (1);
static const int S2_G2_u = (106+0) * (1);
static const int S2_G3_u = (262144+0) * (1);
static const int S2_G4_u = (21+0) * (1);
static const int S2_R0_u = (10+0) * (1);
static const int S2_M1_v = (203895+0) * (1);
static const int S2_M2_v = (63+0) * (1);
static const int S2_NWv = (785641+0) * (1);
static const int S2_RVinc = (775189+0) * (1);
static const int S2_vStep = (65535+0) * (1);
static const int S2_G2_v = (9+0) * (1);
static const int S2_G3_v = (6+0) * (1);
static const int S2_G4_v = (75+0) * (1);
static const int S2_R0_v = (240+0) * (1);
static const int S2_uMin = (13+0) * (1);
static const int S2_uMax = (6401414+0) * (1);
static const int S2_vMin = (54+0) * (1);
static const int S2_vMax = (8388607+0) * (1);
static const int S2_UVH = (1232+0) * (1);
static const int S2_M2_x = (264+0) * (1);
static const int S2_CXW = (890+0) * (1);
static const int S2_XHW = (1129+0) * (1);
static const int S2_XHC = (6341+0) * (1);
static const int S2_UVDET = (351+0) * (1);
static const int S2_mw = (5985+1) * (1);
static const int S2_mwP0 = (18019+1) * (1);
static const int S2_mwMin = (248+1) * (1);
static const int S2_mwMax = (32767+1) * (1);
static const int S2_mwXlo = (36+0) * (1);
static const int S2_mwXhi = (13410+0) * (1);
static const int S2_M1_m = (360447+1) * (1);
static const int S2_M2_m = (3857+1) * (1);
static const int S2_NWm = (45097+1) * (1);
static const int S2_MWinc = (0+1) * (1);
static const int S2_mwStep = (199912+1) * (1);
static const int S2_G2_m = (34+0) * (1);
static const int S2_G3_m = (262144+0) * (1);
static const int S2_G4_m = (131490+0) * (1);
static const int S2_K = (57368+0) * (1);
static const int S2_kMin = (2806366+1) * (1);
static const int S2_kMax = (14484+1) * (1);
static const int S2_RK0 = (4418+0) * (1);
static const int S2_RKQ = (3+0) * (1);
static const int S2_RKS = (809+0) * (1);
static const int S2_RKE = (40+0) * (1);
static const int S2_AGAu = (7988+0) * (1);
static const int S2_AGAv = (49+0) * (1);
static const int S2_AGBuv = (46+0) * (1);
static const int S2_AGAm = (559+0) * (1);
static const int S2_AGB = (121+0) * (1);
static const int S2_E2E = (114+0) * (1);
static const int S2_E2Euv = (69+0) * (1);



static uint S2_MakeCx( uint c2, uint c1, uint cxt ) {
  int Cx;

  Cx = 0;
  Cx = (Cx<<8) + (((c2)&255)); // 11111111
  Cx = (Cx*255) + S2_cx[(cxt)<1?1:((cxt)>255?255:(cxt))]; // 00000000
  return uint(Cx);
}
