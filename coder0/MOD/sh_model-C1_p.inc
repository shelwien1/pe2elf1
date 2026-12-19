
// Generated into MOD/sh_model-C1_p.inc: the C1 knobs and context masks
// (MakeTables), the cell-context builder (MakeIndex).  The C1 cells are a
// Table(), one per context: a fixed array member of C1_T in the shipping
// build, a pointer allocated in C1_Init() in the tuning build.  Same cell
// type and bundle layout as C0 (config.hpp), its own knobs: the second
// counter table the mixer blends with C0.

static const byte C1_cx[256]={ 0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63,64,65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,80,81,82,83,84,85,86,87,88,89,90,91,92,93,94,95,96,97,98,99,100,101,102,103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,119,120,121,122,123,124,125,126,127,128,129,130,131,132,133,134,135,136,137,138,139,140,141,142,143,144,145,146,147,148,149,150,151,152,153,154,155,156,157,158,159,160,161,162,163,164,165,166,167,168,169,170,171,172,173,174,175,176,177,178,179,180,181,182,183,184,185,186,187,188,189,190,191,192,193,194,195,196,197,198,199,200,201,202,203,204,205,206,207,208,209,210,211,212,213,214,215,216,217,218,219,220,221,222,223,224,225,226,227,228,229,230,231,232,233,234,235,236,237,238,239,240,241,242,243,244,245,246,247,248,249,250,251,252,253,254 };


pdesc( C1_mwMax_, 1, "111111111111000" );
static const int C1_mwMax = C1_mwMax_.value * (1);
pdesc( C1_G3_m_, 0, "1000000000000000000" );
static const int C1_G3_m = C1_G3_m_.value * (1);
pdesc( C1_P0_, 1, "100110010000100" );
static const int C1_P0 = C1_P0_.value * (1);
pdesc( C1_P1_, 0, "01011000000001" );
static const int C1_P1 = C1_P1_.value * (1);
pdesc( C1_wr_, 1, "11100101001111" );
static const int C1_wr = C1_wr_.value * (1);
pdesc( C1_wr1_, 0, "100100010010" );
static const int C1_wr1 = C1_wr1_.value * (1);
pdesc( C1_wr1b_, 1, "10111111010001" );
static const int C1_wr1b = C1_wr1b_.value * (1);
pdesc( C1_mw_, 1, "0100010100100" );
static const int C1_mw = C1_mw_.value * (1);
pdesc( C1_K_, 0, "0101010010000000" );
static const int C1_K = C1_K_.value * (1);
pdesc( C1_NWk_, 1, "101000001010101000" );
static const int C1_NWk = C1_NWk_.value * (1);
pdesc( C1_RKinc_, 1, "010000100011011" );
static const int C1_RKinc = C1_RKinc_.value * (1);
pdesc( C1_kStep_, 1, "0010011010111100101" );
static const int C1_kStep = C1_kStep_.value * (1);
pdesc( C1_kMin_, 1, "1001000010101011000000" );
static const int C1_kMin = C1_kMin_.value * (1);
pdesc( C1_kMax_, 1, "001101100001000" );
static const int C1_kMax = C1_kMax_.value * (1);
pdesc( C1_NWm_, 1, "01010100100000011010" );
static const int C1_NWm = C1_NWm_.value * (1);
pdesc( C1_MWinc_, 1, "111110010010100" );
static const int C1_MWinc = C1_MWinc_.value * (1);
pdesc( C1_mwStep_, 1, "00111111100000000000" );
static const int C1_mwStep = C1_mwStep_.value * (1);
pdesc( C1_mwMin_, 1, "000010100000000" );
static const int C1_mwMin = C1_mwMin_.value * (1);
pdesc( C1_M1_m_, 1, "111111111100000000" );
static const int C1_M1_m = C1_M1_m_.value * (1);
pdesc( C1_M2_m_, 1, "001011110111000" );
static const int C1_M2_m = C1_M2_m_.value * (1);
pdesc( C1_M1_k_, 1, "10001110000011100001" );
static const int C1_M1_k = C1_M1_k_.value * (1);
pdesc( C1_M2_k_, 1, "0101111010000000000" );
static const int C1_M2_k = C1_M2_k_.value * (1);
pdesc( C1_G2_m_, 0, "1101000001111" );
static const int C1_G2_m = C1_G2_m_.value * (1);
pdesc( C1_G2_k_, 0, "100000011000011" );
static const int C1_G2_k = C1_G2_k_.value * (1);
pdesc( C1_stP_min_, 1, "001100000111000" );
static const int C1_stP_min = C1_stP_min_.value * (1);
pdesc( C1_leak1_, 1, "0110101101110110" );
static const int C1_leak1 = C1_leak1_.value * (1);
pdesc( C1_leak2_, 1, "1111011100000011" );
static const int C1_leak2 = C1_leak2_.value * (1);
pdesc( C1_mwP0_, 1, "100111111000011" );
static const int C1_mwP0 = C1_mwP0_.value * (1);
pdesc( C1_G3_k_, 0, "0010010001100000111" );
static const int C1_G3_k = C1_G3_k_.value * (1);
pdesc( C1_G4_m_, 0, "0100000000110100010" );
static const int C1_G4_m = C1_G4_m_.value * (1);
pdesc( C1_G4_k_, 0, "0000000000010000000" );
static const int C1_G4_k = C1_G4_k_.value * (1);
pdesc( C1_M1_u_, 0, "111111110000000000" );
static const int C1_M1_u = C1_M1_u_.value * (1);
pdesc( C1_M2_u_, 0, "11111101011" );
static const int C1_M2_u = C1_M2_u_.value * (1);
pdesc( C1_M2_x_, 0, "11010110110" );
static const int C1_M2_x = C1_M2_x_.value * (1);
pdesc( C1_NWu_, 0, "001100000100100000000" );
static const int C1_NWu = C1_NWu_.value * (1);
pdesc( C1_RUinc_, 0, "111110101000100010" );
static const int C1_RUinc = C1_RUinc_.value * (1);
pdesc( C1_uStep_, 0, "1111000010111111000" );
static const int C1_uStep = C1_uStep_.value * (1);
pdesc( C1_uMin_, 0, "1100010111" );
static const int C1_uMin = C1_uMin_.value * (1);
pdesc( C1_uMax_, 0, "10100101011011110100000" );
static const int C1_uMax = C1_uMax_.value * (1);
pdesc( C1_vMin_, 0, "1111001100" );
static const int C1_vMin = C1_vMin_.value * (1);
pdesc( C1_vMax_, 0, "11110011110100000000010" );
static const int C1_vMax = C1_vMax_.value * (1);
pdesc( C1_G2_u_, 0, "000000000" );
static const int C1_G2_u = C1_G2_u_.value * (1);
pdesc( C1_G3_u_, 0, "01000000000000000000" );
static const int C1_G3_u = C1_G3_u_.value * (1);
pdesc( C1_G4_u_, 0, "00001101011" );
static const int C1_G4_u = C1_G4_u_.value * (1);
pdesc( C1_R0_u_, 0, "10011100" );
static const int C1_R0_u = C1_R0_u_.value * (1);
pdesc( C1_M1_v_, 0, "111111111001100000" );
static const int C1_M1_v = C1_M1_v_.value * (1);
pdesc( C1_M2_v_, 0, "100101000" );
static const int C1_M2_v = C1_M2_v_.value * (1);
pdesc( C1_NWv_, 0, "01101010110100100000" );
static const int C1_NWv = C1_NWv_.value * (1);
pdesc( C1_RVinc_, 0, "01010000000000000000" );
static const int C1_RVinc = C1_RVinc_.value * (1);
pdesc( C1_vStep_, 0, "001001111010000000" );
static const int C1_vStep = C1_vStep_.value * (1);
pdesc( C1_G2_v_, 0, "000000110" );
static const int C1_G2_v = C1_G2_v_.value * (1);
pdesc( C1_G3_v_, 0, "01000000000000000000" );
static const int C1_G3_v = C1_G3_v_.value * (1);
pdesc( C1_G4_v_, 0, "00010000001" );
static const int C1_G4_v = C1_G4_v_.value * (1);
pdesc( C1_R0_v_, 0, "00000000" );
static const int C1_R0_v = C1_R0_v_.value * (1);
pdesc( C1_UVH_, 0, "010001000000" );
static const int C1_UVH = C1_UVH_.value * (1);
pdesc( C1_CXW_, 0, "01111110111" );
static const int C1_CXW = C1_CXW_.value * (1);
pdesc( C1_XHW_, 0, "01110011000" );
static const int C1_XHW = C1_XHW_.value * (1);
pdesc( C1_UVDET_, 0, "010111000" );
static const int C1_UVDET = C1_UVDET_.value * (1);
pdesc( C1_XHC_, 0, "0000000000000" );
static const int C1_XHC = C1_XHC_.value * (1);
pdesc( C1_mwXlo_, 0, "010111001" );
static const int C1_mwXlo = C1_mwXlo_.value * (1);
pdesc( C1_mwXhi_, 0, "1100100010000000" );
static const int C1_mwXhi = C1_mwXhi_.value * (1);
pdesc( C1_AGAu_, 0, "100011101010" );
static const int C1_AGAu = C1_AGAu_.value * (1);
pdesc( C1_AGAv_, 0, "010000000000" );
static const int C1_AGAv = C1_AGAv_.value * (1);
pdesc( C1_AGAm_, 0, "000001111110" );
static const int C1_AGAm = C1_AGAm_.value * (1);
pdesc( C1_AGAk_, 0, "000001000101" );
static const int C1_AGAk = C1_AGAk_.value * (1);
pdesc( C1_AGB_, 0, "0100010100" );
static const int C1_AGB = C1_AGB_.value * (1);
pdesc( C1_AGBuv_, 0, "0101001100" );
static const int C1_AGBuv = C1_AGBuv_.value * (1);
pdesc( C1_E2E_, 0, "100000000" );
static const int C1_E2E = C1_E2E_.value * (1);
pdesc( C1_E2Euv_, 0, "011001010" );
static const int C1_E2Euv = C1_E2Euv_.value * (1);



static uint C1_MakeCx( uint c2, uint c1, uint cxt ) {
  int Cx;

  Cx = 0;
  Cx = (Cx<<8) + (((c1)&255)); // 11111111
  Cx = (Cx*255) + C1_cx[(cxt)<1?1:((cxt)>255?255:(cxt))]; // 00000000
  return uint(Cx);
}

