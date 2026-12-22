
// Generated into MOD/sh_model-M0_p.inc: the M0 knobs and context masks
// (MakeTables), the mixer-context builder (MakeIndex).  The mixer cells are
// a Table(), one per context: a fixed array member of M0_T in the shipping
// build, a pointer allocated in M0_Init() in the tuning build.

static const byte M0_cx[256]={ 0,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63,64,65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,80,81,82,83,84,85,86,87,88,89,90,91,92,93,94,95,96,97,98,99,100,101,102,103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,119,120,121,122,123,124,125,126,127,128,129,130,131,132,133,134,135,136,137,138,139,140,141,142,143,144,145,146,147,148,149,150,151,152,153,154,155,156,157,158,159,160,161,162,163,164,165,166,167,168,169,170,171,172,173,174,175,176,177,178,179,180,181,182,183,184,185,186,187,188,189,190,191,192,193,194,195,196,197,198,199,200,201,202,203,204,205,206,207,208,209,210,211,212,213,214,215,216,217,218,219,220,221,222,223,224,225,226,227,228,229,230,231,232,233,234,235,236,237,238,239,240,241,242,243,244,245,246,247,248,249,250,251,252,253,254 };


static const int M0_W0 = (12884+0) * (1);
static const int M0_Wclip = (689+0) * (1);
static const int M0_Bclip = (876+0) * (1);
static const int M0_Pmin = (21475+0) * (1);
static const int M0_M1w = (523792+0) * (1);
static const int M0_M2w = (73984+0) * (1);
static const int M0_NWw = (258066+0) * (1);
static const int M0_INCw = (87044+0) * (1);
static const int M0_STEPw = (252140+0) * (1);
static const int M0_G2w = (86+0) * (1);
static const int M0_DCw = (76+0) * (1);
static const int M0_RCw = (120+0) * (1);
static const int M0_NAGw = (1+0) * (1);
static const int M0_M1b = (522393+0) * (1);
static const int M0_M2b = (10674+0) * (1);
static const int M0_NWb = (1036384+0) * (1);
static const int M0_INCb = (83775+0) * (1);
static const int M0_STEPb = (524287+0) * (1);
static const int M0_G2b = (2+0) * (1);
static const int M0_DCb = (55+0) * (1);
static const int M0_RCb = (30333+0) * (1);
static const int M0_NAGb = (1+0) * (1);
static const int M0_AGAw = (183+0) * (1);
static const int M0_AGAb = (170+0) * (1);
static const int M0_AGB = (8+0) * (1);
static const int M0_BPRI = (95+0) * (1);
static const int M0_E2E = (183+0) * (1);
static const int M0_GBOX = (584+0) * (1);
static const int M0_M1g = (524287+0) * (1);
static const int M0_M2g = (0+0) * (1);
static const int M0_NWg = (1036384+0) * (1);
static const int M0_INCg = (76594+0) * (1);
static const int M0_STEPg = (512096+0) * (1);
static const int M0_G2g = (12+0) * (1);
static const int M0_DCg = (242+0) * (1);
static const int M0_RCg = (27391+0) * (1);
static const int M0_NAGg = (1+0) * (1);
static const int M0_E0W = (289+0) * (1);
static const int M0_E0B = (334+0) * (1);
static const int M0_E0G = (277+0) * (1);
static const int M0_EQW = (405+0) * (1);
static const int M0_EQB = (3+0) * (1);
static const int M0_EQG = (288+0) * (1);
static const int M0_EKS = (578+0) * (1);
static const int M0_EKBP = (134+0) * (1);
static const int M0_EKWP = (0+0) * (1);
static const int M0_EKGP = (174+0) * (1);
static const int M0_MRRW = (72+0) * (1);
static const int M0_MRRB = (168+0) * (1);
static const int M0_MRRG = (136+0) * (1);
static const int M0_ZRRW = (128+0) * (1);
static const int M0_ZRRB = (128+0) * (1);
static const int M0_ZRRG = (128+0) * (1);
static const int M0_ZRAG = (8+0) * (1);



static uint M0_MakeCx( uint c2, uint c1, uint cxt ) {
  int Cx;

  Cx = 0;
  Cx = (Cx<<8) + (((c2)&255)); // 11111111
  Cx = (Cx<<2) + ((((c1)>>6)&3)); // 11000000
  Cx = (Cx*255) + M0_cx[(cxt)<1?1:((cxt)>255?255:(cxt))]; // 00000000
  return uint(Cx);
}

