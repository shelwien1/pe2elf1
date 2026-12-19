
// Generated into MOD/sh_model-C0_p.inc: the C0 knobs and context masks
// (MakeTables), the cell-context builder (MakeIndex).  The order-1 cells
// are a Table(), one per context: a fixed array member of C0_T in the
// shipping build, a pointer allocated in C0_Init() in the tuning build.

static const byte C0_cx[256]={ 0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63,64,65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,80,81,82,83,84,85,86,87,88,89,90,91,92,93,94,95,96,97,98,99,100,101,102,103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,119,120,121,122,123,124,125,126,127,128,129,130,131,132,133,134,135,136,137,138,139,140,141,142,143,144,145,146,147,148,149,150,151,152,153,154,155,156,157,158,159,160,161,162,163,164,165,166,167,168,169,170,171,172,173,174,175,176,177,178,179,180,181,182,183,184,185,186,187,188,189,190,191,192,193,194,195,196,197,198,199,200,201,202,203,204,205,206,207,208,209,210,211,212,213,214,215,216,217,218,219,220,221,222,223,224,225,226,227,228,229,230,231,232,233,234,235,236,237,238,239,240,241,242,243,244,245,246,247,248,249,250,251,252,253,254 };


pdesc( C0_mwMax_, 1, "111111111101110" );
static const int C0_mwMax = C0_mwMax_.value * (1);
pdesc( C0_G3_m_, 0, "1000000000000000000" );
static const int C0_G3_m = C0_G3_m_.value * (1);
pdesc( C0_P0_, 1, "010000000000000" );
static const int C0_P0 = C0_P0_.value * (1);
pdesc( C0_P1_, 0, "00111001001001" );
static const int C0_P1 = C0_P1_.value * (1);
pdesc( C0_wr_, 1, "10000001000011" );
static const int C0_wr = C0_wr_.value * (1);
pdesc( C0_wr1_, 0, "110000000000" );
static const int C0_wr1 = C0_wr1_.value * (1);
pdesc( C0_wr1b_, 1, "10111111010001" );
static const int C0_wr1b = C0_wr1b_.value * (1);
pdesc( C0_mw_, 1, "0011100000000" );
static const int C0_mw = C0_mw_.value * (1);
pdesc( C0_K_, 0, "0110000001101000" );
static const int C0_K = C0_K_.value * (1);
pdesc( C0_NWk_, 1, "110010010100000000" );
static const int C0_NWk = C0_NWk_.value * (1);
pdesc( C0_RKinc_, 1, "010000110000001" );
static const int C0_RKinc = C0_RKinc_.value * (1);
pdesc( C0_kStep_, 1, "1110011110110110101" );
static const int C0_kStep = C0_kStep_.value * (1);
pdesc( C0_kMin_, 1, "1000100000100100000011" );
static const int C0_kMin = C0_kMin_.value * (1);
pdesc( C0_kMax_, 1, "001101101100001" );
static const int C0_kMax = C0_kMax_.value * (1);
pdesc( C0_NWm_, 1, "01010100100000011010" );
static const int C0_NWm = C0_NWm_.value * (1);
pdesc( C0_MWinc_, 1, "000011001000000" );
static const int C0_MWinc = C0_MWinc_.value * (1);
pdesc( C0_mwStep_, 1, "00110111101100001000" );
static const int C0_mwStep = C0_mwStep_.value * (1);
pdesc( C0_mwMin_, 1, "000000000000000" );
static const int C0_mwMin = C0_mwMin_.value * (1);
pdesc( C0_M1_m_, 1, "111111111100000000" );
static const int C0_M1_m = C0_M1_m_.value * (1);
pdesc( C0_M2_m_, 1, "000111010111110" );
static const int C0_M2_m = C0_M2_m_.value * (1);
pdesc( C0_M1_k_, 1, "00111110101010111010" );
static const int C0_M1_k = C0_M1_k_.value * (1);
pdesc( C0_M2_k_, 1, "0000001101111000000" );
static const int C0_M2_k = C0_M2_k_.value * (1);
pdesc( C0_G2_m_, 0, "1101000001111" );
static const int C0_G2_m = C0_G2_m_.value * (1);
pdesc( C0_G2_k_, 0, "000101000101111" );
static const int C0_G2_k = C0_G2_k_.value * (1);
pdesc( C0_stP_min_, 1, "111111110000000" );
static const int C0_stP_min = C0_stP_min_.value * (1);
pdesc( C0_leak1_, 1, "0111111011101000" );
static const int C0_leak1 = C0_leak1_.value * (1);
pdesc( C0_leak2_, 1, "1111011100000011" );
static const int C0_leak2 = C0_leak2_.value * (1);
pdesc( C0_mwP0_, 1, "100101011000001" );
static const int C0_mwP0 = C0_mwP0_.value * (1);
pdesc( C0_G3_k_, 0, "0010010001100000111" );
static const int C0_G3_k = C0_G3_k_.value * (1);
pdesc( C0_G4_m_, 0, "0100000000110100010" );
static const int C0_G4_m = C0_G4_m_.value * (1);
pdesc( C0_G4_k_, 0, "0010001101000001011" );
static const int C0_G4_k = C0_G4_k_.value * (1);
pdesc( C0_M1_u_, 0, "111111110000000000" );
static const int C0_M1_u = C0_M1_u_.value * (1);
pdesc( C0_M2_u_, 0, "10101010110" );
static const int C0_M2_u = C0_M2_u_.value * (1);
pdesc( C0_M2_x_, 0, "11011000110" );
static const int C0_M2_x = C0_M2_x_.value * (1);
pdesc( C0_NWu_, 0, "001101010101111101011" );
static const int C0_NWu = C0_NWu_.value * (1);
pdesc( C0_RUinc_, 0, "010011000011010001" );
static const int C0_RUinc = C0_RUinc_.value * (1);
pdesc( C0_uStep_, 0, "1110010011101000000" );
static const int C0_uStep = C0_uStep_.value * (1);
pdesc( C0_uMin_, 0, "0100100100" );
static const int C0_uMin = C0_uMin_.value * (1);
pdesc( C0_uMax_, 0, "01010000111000000000000" );
static const int C0_uMax = C0_uMax_.value * (1);
pdesc( C0_vMin_, 0, "1110001101" );
static const int C0_vMin = C0_vMin_.value * (1);
pdesc( C0_vMax_, 0, "01100101100100000100000" );
static const int C0_vMax = C0_vMax_.value * (1);
pdesc( C0_G2_u_, 0, "000000000" );
static const int C0_G2_u = C0_G2_u_.value * (1);
pdesc( C0_G3_u_, 0, "01000000000000000000" );
static const int C0_G3_u = C0_G3_u_.value * (1);
pdesc( C0_G4_u_, 0, "00001000011" );
static const int C0_G4_u = C0_G4_u_.value * (1);
pdesc( C0_R0_u_, 0, "10111000" );
static const int C0_R0_u = C0_R0_u_.value * (1);
pdesc( C0_M1_v_, 0, "101101001001011100" );
static const int C0_M1_v = C0_M1_v_.value * (1);
pdesc( C0_M2_v_, 0, "000001111" );
static const int C0_M2_v = C0_M2_v_.value * (1);
pdesc( C0_NWv_, 0, "01010001000000001001" );
static const int C0_NWv = C0_NWv_.value * (1);
pdesc( C0_RVinc_, 0, "00010000010000101011" );
static const int C0_RVinc = C0_RVinc_.value * (1);
pdesc( C0_vStep_, 0, "001001111010000000" );
static const int C0_vStep = C0_vStep_.value * (1);
pdesc( C0_G2_v_, 0, "000000010" );
static const int C0_G2_v = C0_G2_v_.value * (1);
pdesc( C0_G3_v_, 0, "01000000000000000000" );
static const int C0_G3_v = C0_G3_v_.value * (1);
pdesc( C0_G4_v_, 0, "10101101100" );
static const int C0_G4_v = C0_G4_v_.value * (1);
pdesc( C0_R0_v_, 0, "00000000" );
static const int C0_R0_v = C0_R0_v_.value * (1);
pdesc( C0_UVH_, 0, "100111111110" );
static const int C0_UVH = C0_UVH_.value * (1);
pdesc( C0_CXW_, 0, "10011100100" );
static const int C0_CXW = C0_CXW_.value * (1);
pdesc( C0_XHW_, 0, "01110011000" );
static const int C0_XHW = C0_XHW_.value * (1);
pdesc( C0_UVDET_, 0, "010000100" );
static const int C0_UVDET = C0_UVDET_.value * (1);
pdesc( C0_XHC_, 0, "0000000000000" );
static const int C0_XHC = C0_XHC_.value * (1);
pdesc( C0_mwXlo_, 0, "100000111" );
static const int C0_mwXlo = C0_mwXlo_.value * (1);
pdesc( C0_mwXhi_, 0, "0100000000000000" );
static const int C0_mwXhi = C0_mwXhi_.value * (1);
pdesc( C0_AGAu_, 0, "000011001000" );
static const int C0_AGAu = C0_AGAu_.value * (1);
pdesc( C0_AGAv_, 0, "111010000010" );
static const int C0_AGAv = C0_AGAv_.value * (1);
pdesc( C0_AGAm_, 0, "000110101101" );
static const int C0_AGAm = C0_AGAm_.value * (1);
pdesc( C0_AGAk_, 0, "011001100000" );
static const int C0_AGAk = C0_AGAk_.value * (1);
pdesc( C0_AGB_, 0, "1101011100" );
static const int C0_AGB = C0_AGB_.value * (1);
pdesc( C0_AGBuv_, 0, "1111000000" );
static const int C0_AGBuv = C0_AGBuv_.value * (1);
pdesc( C0_E2E_, 0, "011010000" );
static const int C0_E2E = C0_E2E_.value * (1);
pdesc( C0_E2Euv_, 0, "010011101" );
static const int C0_E2Euv = C0_E2Euv_.value * (1);



static uint C0_MakeCx( uint c2, uint c1, uint cxt ) {
  int Cx;

  Cx = 0;
  Cx = (Cx<<8) + (((c2)&255)); // 11111111
  Cx = (Cx<<8) + (((c1)&255)); // 11111111
  Cx = (Cx*255) + C0_cx[(cxt)<1?1:((cxt)>255?255:(cxt))]; // 00000000
  return uint(Cx);
}

