
// Generated into MOD/sh_model-S0_p.inc: the S0 knobs and context masks
// (MakeTables), the row-context builder (MakeIndex).  The SSE cells are a
// Table(), NB per row context: a fixed array member of S0_T in the shipping
// build (NB folded), a pointer allocated in S0_Init() in the tuning build.

pmask( S0_c1, "00000000" );
pmask2( S0_cx, "00000000" );


pdesc( S0_NB_, 2, "00111" );
static const int S0_NB = S0_NB_.value * (1);
pdesc( S0_LIM_, 0, "011100011110" );
static const int S0_LIM = S0_LIM_.value * (1);
pdesc( S0_T0_, 0, "1111110111001" );
static const int S0_T0 = S0_T0_.value * (1);
pdesc( S0_UPD_, 0, "11" );
static const int S0_UPD = S0_UPD_.value * (1);
pdesc( S0_UPMIN_, 0, "00000000" );
static const int S0_UPMIN = S0_UPMIN_.value * (1);
pdesc( S0_wr_, 1, "00101011110011" );
static const int S0_wr = S0_wr_.value * (1);
pdesc( S0_wr1_, 0, "111010000100" );
static const int S0_wr1 = S0_wr1_.value * (1);
pdesc( S0_wr1b_, 1, "11101100111000" );
static const int S0_wr1b = S0_wr1b_.value * (1);
pdesc( S0_mw_, 1, "1011111000000" );
static const int S0_mw = S0_mw_.value * (1);
pdesc( S0_K_, 0, "1000000110001010" );
static const int S0_K = S0_K_.value * (1);
pdesc( S0_NWk_, 1, "000101011110011100" );
static const int S0_NWk = S0_NWk_.value * (1);
pdesc( S0_RKinc_, 1, "100001001001011" );
static const int S0_RKinc = S0_RKinc_.value * (1);
pdesc( S0_kStep_, 1, "00000110101100011" );
static const int S0_kStep = S0_kStep_.value * (1);
pdesc( S0_kMin_, 1, "0001110100000000010000" );
static const int S0_kMin = S0_kMin_.value * (1);
pdesc( S0_kMax_, 1, "010101010011010" );
static const int S0_kMax = S0_kMax_.value * (1);
pdesc( S0_M1_k_, 1, "10001111101110110010" );
static const int S0_M1_k = S0_M1_k_.value * (1);
pdesc( S0_M2_k_, 1, "000011000011001100" );
static const int S0_M2_k = S0_M2_k_.value * (1);
pdesc( S0_G2_k_, 0, "000000000000001" );
static const int S0_G2_k = S0_G2_k_.value * (1);
pdesc( S0_G3_k_, 0, "0011000000000000101" );
static const int S0_G3_k = S0_G3_k_.value * (1);
pdesc( S0_G4_k_, 0, "0000000000000100000" );
static const int S0_G4_k = S0_G4_k_.value * (1);
pdesc( S0_NWm_, 1, "01000100010010001101" );
static const int S0_NWm = S0_NWm_.value * (1);
pdesc( S0_MWinc_, 1, "010010110011111" );
static const int S0_MWinc = S0_MWinc_.value * (1);
pdesc( S0_mwStep_, 1, "111010000001100100" );
static const int S0_mwStep = S0_mwStep_.value * (1);
pdesc( S0_mwMin_, 1, "000000011011010" );
static const int S0_mwMin = S0_mwMin_.value * (1);
pdesc( S0_mwMax_, 1, "001011110011001" );
static const int S0_mwMax = S0_mwMax_.value * (1);
pdesc( S0_M1_m_, 1, "011110010011010000" );
static const int S0_M1_m = S0_M1_m_.value * (1);
pdesc( S0_M2_m_, 1, "000000010000010" );
static const int S0_M2_m = S0_M2_m_.value * (1);
pdesc( S0_G2_m_, 0, "0000000000010" );
static const int S0_G2_m = S0_G2_m_.value * (1);
pdesc( S0_G3_m_, 0, "1000000000000000000" );
static const int S0_G3_m = S0_G3_m_.value * (1);
pdesc( S0_G4_m_, 0, "0100000000110100010" );
static const int S0_G4_m = S0_G4_m_.value * (1);
pdesc( S0_mwXlo_, 0, "001000111" );
static const int S0_mwXlo = S0_mwXlo_.value * (1);
pdesc( S0_mwXhi_, 0, "0011011111011111" );
static const int S0_mwXhi = S0_mwXhi_.value * (1);
pdesc( S0_mwP0_, 1, "100000101111011" );
static const int S0_mwP0 = S0_mwP0_.value * (1);
pdesc( S0_M1_u_, 0, "111101000011000000" );
static const int S0_M1_u = S0_M1_u_.value * (1);
pdesc( S0_M2_u_, 0, "00000000000" );
static const int S0_M2_u = S0_M2_u_.value * (1);
pdesc( S0_M2_x_, 0, "10001010000" );
static const int S0_M2_x = S0_M2_x_.value * (1);
pdesc( S0_NWu_, 0, "001111110110111010010" );
static const int S0_NWu = S0_NWu_.value * (1);
pdesc( S0_RUinc_, 0, "001111010000101110" );
static const int S0_RUinc = S0_RUinc_.value * (1);
pdesc( S0_uStep_, 0, "11110100001101010" );
static const int S0_uStep = S0_uStep_.value * (1);
pdesc( S0_uMin_, 0, "0000001101" );
static const int S0_uMin = S0_uMin_.value * (1);
pdesc( S0_uMax_, 0, "01010001100011101110000" );
static const int S0_uMax = S0_uMax_.value * (1);
pdesc( S0_vMin_, 0, "0000110000" );
static const int S0_vMin = S0_vMin_.value * (1);
pdesc( S0_vMax_, 0, "01011110001110111100000" );
static const int S0_vMax = S0_vMax_.value * (1);
pdesc( S0_G2_u_, 0, "100001011" );
static const int S0_G2_u = S0_G2_u_.value * (1);
pdesc( S0_G3_u_, 0, "01000000000000000000" );
static const int S0_G3_u = S0_G3_u_.value * (1);
pdesc( S0_G4_u_, 0, "00000010001" );
static const int S0_G4_u = S0_G4_u_.value * (1);
pdesc( S0_R0_u_, 0, "00000010" );
static const int S0_R0_u = S0_R0_u_.value * (1);
pdesc( S0_M1_v_, 0, "100011101000000101" );
static const int S0_M1_v = S0_M1_v_.value * (1);
pdesc( S0_M2_v_, 0, "000110011" );
static const int S0_M2_v = S0_M2_v_.value * (1);
pdesc( S0_NWv_, 0, "01000101110100110100" );
static const int S0_NWv = S0_NWv_.value * (1);
pdesc( S0_RVinc_, 0, "10101000001110100001" );
static const int S0_RVinc = S0_RVinc_.value * (1);
pdesc( S0_vStep_, 0, "1010011110000111" );
static const int S0_vStep = S0_vStep_.value * (1);
pdesc( S0_G2_v_, 0, "000100000" );
static const int S0_G2_v = S0_G2_v_.value * (1);
pdesc( S0_G3_v_, 0, "00000000000000001000" );
static const int S0_G3_v = S0_G3_v_.value * (1);
pdesc( S0_G4_v_, 0, "00001001110" );
static const int S0_G4_v = S0_G4_v_.value * (1);
pdesc( S0_R0_v_, 0, "11111110" );
static const int S0_R0_v = S0_R0_v_.value * (1);
pdesc( S0_UVH_, 0, "000100000000" );
static const int S0_UVH = S0_UVH_.value * (1);
pdesc( S0_CXW_, 0, "00110111001" );
static const int S0_CXW = S0_CXW_.value * (1);
pdesc( S0_XHW_, 0, "10100111010" );
static const int S0_XHW = S0_XHW_.value * (1);
pdesc( S0_UVDET_, 0, "110110000" );
static const int S0_UVDET = S0_UVDET_.value * (1);
pdesc( S0_XHC_, 0, "1100011000101" );
static const int S0_XHC = S0_XHC_.value * (1);
pdesc( S0_leak1_, 1, "1111000111110100" );
static const int S0_leak1 = S0_leak1_.value * (1);
pdesc( S0_leak2_, 1, "0000000001001001" );
static const int S0_leak2 = S0_leak2_.value * (1);
pdesc( S0_stP_min_, 1, "111110011111101" );
static const int S0_stP_min = S0_stP_min_.value * (1);
pdesc( S0_AGAu_, 0, "011101001010" );
static const int S0_AGAu = S0_AGAu_.value * (1);
pdesc( S0_AGAv_, 0, "000111111111" );
static const int S0_AGAv = S0_AGAv_.value * (1);
pdesc( S0_AGAm_, 0, "101110001001" );
static const int S0_AGAm = S0_AGAm_.value * (1);
pdesc( S0_AGAk_, 0, "000000000010" );
static const int S0_AGAk = S0_AGAk_.value * (1);
pdesc( S0_AGB_, 0, "0101000111" );
static const int S0_AGB = S0_AGB_.value * (1);
pdesc( S0_AGBuv_, 0, "0010011011" );
static const int S0_AGBuv = S0_AGBuv_.value * (1);
pdesc( S0_E2E_, 0, "111111111" );
static const int S0_E2E = S0_E2E_.value * (1);
pdesc( S0_E2Euv_, 0, "101101010" );
static const int S0_E2Euv = S0_E2Euv_.value * (1);



// Row context of the SSE stage: c1 = the last byte, cxt = the bit-tree node
// (1..255).  One row of NB cells per context, starting at cell
// S0_MakeCx(c1, cxt) * CP_S0::NB.
static uint S0_MakeCx( uint c1, uint cxt ) {
  int Cx;

  Cx = 0;
  S0_c1.inc( Cx, c1 );
  S0_cx.inc( Cx, cxt );
  return uint(Cx);
}

