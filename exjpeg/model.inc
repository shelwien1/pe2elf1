// exjpeg - bit-exact models of the lossy half of common JPEG decoders:
// dequantization + IDCT, chroma upsampling, colour conversion.
// The arithmetic (constants, rounding) reproduces IJG libjpeg 6b/9, libjpeg-turbo,
// thorfdbg/libjpeg, stb_image and ffmpeg (mjpeg + swscale). Nothing here may depend on FP contraction,
// since the unpacker has to reproduce the packer's prediction exactly.

#if defined(__FLT_EVAL_METHOD__) && __FLT_EVAL_METHOD__ != 0
#error "the float IDCTs need plain single precision: add -msse2 -mfpmath=sse for 32-bit x86"
#endif

enum { IDCT_SLOW, IDCT_FAST, IDCT_FAST9, IDCT_FLTC, IDCT_FLTS, IDCT_FLT6, IDCT_FLT9, IDCT_STB, IDCT_THOR, IDCT_FF, IDCT_N };
// SWF: swscale's bicubic filter in both directions, SWH: the same, but for pairs of pixels
enum { UPS_REPL, UPS_IJG, UPS_DCT, UPS_STB, UPS_THOR, UPS_SWF, UPS_SWH, UPS_N };
// FF*: swscale: S = x86 SIMD, F = full chroma resolution, C = tables; X = F after UPS_SWF, H = S after UPS_SWH
enum { COL_GRAY, COL_RGB, COL_YCC6, COL_YCC9, COL_STB, COL_THOR, COL_FFS, COL_FFF, COL_FFC, COL_FFX, COL_FFH, COL_N };

static const char *const idct_name[IDCT_N] = {"islow", "ifast", "ifast9", "float", "float-sse", "float-6b", "float-ijg9", "stb", "thor", "ffmpeg"};
static const char *const ups_name[UPS_N] = {"replicate", "fancy", "dct-scaled", "stb", "thor", "bicubic", "bicubic-half"};
static const char *const col_name[COL_N] = {"gray", "rgb", "ycc", "ycc-ijg9", "ycc-stb", "ycc-thor", "ycc-sws-simd", "ycc-sws-full", "ycc-sws-c", "ycc-sws-bicubic", "ycc-sws-half"};

// samples of IDCT_THOR keep 4 fractional bits up to the final colour conversion
inline int idct_frac(int idct) { return idct == IDCT_THOR ? 4 : 0; }
// fractional bits of the upsampled chroma
inline int chroma_frac(int color) { return color == COL_THOR ? 4 : color == COL_FFX ? 9 : color == COL_FFH ? 3 : 0; }
// colour models which come with one specific IDCT; -1 = any
inline int color_idct(int color) { return color == COL_THOR ? int(IDCT_THOR) : color == COL_FFX || color == COL_FFH ? int(IDCT_FF) : -1; }

struct Params {
  int W, H;   // JPEG image size
  int nc;     // components (1 or 3)
  int hs, vs; // chroma subsampling, 1/2/4
  int idct, ups, color;
  u16 q[3][64];       // quant tables, natural (row-major) order
  int px, py, pw, ph; // place inside of a larger image (pw=0: none), for filters which depend on the absolute position
  int fw() const { return pw ? pw : W; }
  int fh() const { return ph ? ph : H; }
  // swscale's generic scaler (not used for 4:2:x with even height) leaves the last 2 lines to its C code
  bool tail(int y) const { return (color == COL_FFH || (color == COL_FFS && (fh() & 1))) && y + py >= fh() - 2; }
  int cw(int c) const { return c ? cdiv(W, hs) : W; } // component size in samples
  int ch(int c) const { return c ? cdiv(H, vs) : H; }
  int mcux() const { return cdiv(W, 8 * (nc > 1 ? hs : 1)); }
  int mcuy() const { return cdiv(H, 8 * (nc > 1 ? vs : 1)); }
  int bw(int c) const { return mcux() * ((c || nc == 1) ? 1 : hs); } // size in blocks, MCU-padded
  int bh(int c) const { return mcuy() * ((c || nc == 1) ? 1 : vs); }
  // size of the IDCT output block (16 for chroma of IJG v7+ "DCT scaling" upsampling)
  int ibw(int c) const { return (c && ups == UPS_DCT && hs > 1) ? 16 : 8; }
  int ibh(int c) const { return (c && ups == UPS_DCT && vs > 1) ? 16 : 8; }
  // remaining replication factors after the IDCT stage
  int rh() const { return ups == UPS_DCT && hs > 1 ? hs / 2 : hs; }
  int rv() const { return ups == UPS_DCT && vs > 1 ? vs / 2 : vs; }
};

struct Coefs {
  int bw = 0, bh = 0;
  Buf<s16> d;
  s16 *at(int x, int y) { return &d[(size_t(y) * bw + x) * 64]; }
  const s16 *at(int x, int y) const { return &d[(size_t(y) * bw + x) * 64]; }
  void init(int w, int h) {
    bw = w;
    bh = h;
    d.resize(size_t(w) * h * 64);
    d.zero();
  }
  void clear() { d.n = 0; }
  void copy(const Coefs &k) {
    bw = k.bw;
    bh = k.bh;
    d.copy(k.d);
  }
  void swap(Coefs &k) {
    ::swap(bw, k.bw);
    ::swap(bh, k.bh);
    d.swap(k.d);
  }
};

struct Plane {
  int w = 0, h = 0;
  Buf<int> d;
  void init(int W, int H) { // (not cleared)
    w = W;
    h = H;
    d.resize(size_t(W) * H);
  }
  int *row(int y) { return &d[size_t(y) * w]; }
  const int *row(int y) const { return &d[size_t(y) * w]; }
};

// planes of the size of the image, used by everything that decodes one: upsampled components, one component
// before that, half upsampled one. (never by more than one thread)
static struct {
  Plane U[3], C, T;
} g_work;

// ---- 1-D kernels -----------------------------------------------------------------------------

// Loeffler-Ligtenberg-Moschytz IDCT with CB-bit constants; K = signed constants
struct LLM {
  int cb;
  int K[12];
};
//                         .5412  -1.8478  .7654  1.1759   .2986   2.0531   3.0727  1.5013  -.9000   -2.5629  -1.9616  -.3902
static const LLM llm13 = {13, {4433, -15137, 6270, 9633, 2446, 16819, 25172, 12299, -7373, -20995, -16069, -3196}};
static const LLM llm9 = {9, {277, -946, 392, 602, 153, 1051, 1573, 769, -461, -1312, -1004, -200}};
static const LLM llm12 = {12, {2217, -7567, 3135, 4816, 1223, 8410, 12586, 6149, -3685, -10497, -8034, -1597}};

inline void llm8(const int *s, int d, int *o, const LLM &L, int bias) {
  const int *K = L.K;
  int z1 = (s[2 * d] + s[6 * d]) * K[0], t2 = z1 + s[6 * d] * K[1], t3 = z1 + s[2 * d] * K[2];
  int t0 = (s[0] + s[4 * d]) * (1 << L.cb) + bias, t1 = (s[0] - s[4 * d]) * (1 << L.cb) + bias;
  int e0 = t0 + t3, e3 = t0 - t3, e1 = t1 + t2, e2 = t1 - t2;
  int a0 = s[7 * d], a1 = s[5 * d], a2 = s[3 * d], a3 = s[1 * d];
  int z5 = (a0 + a2 + a1 + a3) * K[3];
  int y1 = (a0 + a3) * K[8], y2 = (a1 + a2) * K[9], y3 = (a0 + a2) * K[10] + z5, y4 = (a1 + a3) * K[11] + z5;
  a0 = a0 * K[4] + y1 + y3;
  a1 = a1 * K[5] + y2 + y4;
  a2 = a2 * K[6] + y2 + y3;
  a3 = a3 * K[7] + y1 + y4;
  o[0] = e0 + a3;
  o[7] = e0 - a3;
  o[1] = e1 + a2;
  o[6] = e1 - a2;
  o[2] = e2 + a1;
  o[5] = e2 - a1;
  o[3] = e3 + a0;
  o[4] = e3 - a0;
}

// 16-point IDCT of 8 coefficients (IJG v7+), 13-bit constants
inline void idct16(const int *s, int d, int *o, int bias) {
  int t0 = s[0] * 8192 + bias, t1 = s[4 * d] * 10703, t2 = s[4 * d] * 4433;
  int a = t0 + t1, b = t0 - t1, c = t0 + t2, e = t0 - t2;
  int z1 = s[2 * d], z2 = s[6 * d], z3 = z1 - z2, z4 = z3 * 2260;
  z3 *= 11363;
  t0 = z3 + z2 * 20995;
  t1 = z4 + z1 * 7373;
  t2 = z3 - z1 * 4926;
  int t3 = z4 - z2 * 4176;
  int E[8] = {a + t0, c + t1, e + t2, b + t3, b - t3, e - t2, c - t1, a - t0};
  z1 = s[1 * d];
  z2 = s[3 * d];
  z3 = s[5 * d];
  z4 = s[7 * d];
  int O[8], u;
  O[1] = (z1 + z2) * 11086;
  O[2] = (z1 + z3) * 10217;
  O[3] = (z1 + z4) * 8956;
  O[4] = (z1 - z4) * 7350;
  O[5] = (z1 + z3) * 5461;
  O[6] = (z1 - z2) * 3363;
  O[0] = O[1] + O[2] + O[3] - z1 * 18730;
  O[7] = O[4] + O[5] + O[6] - z1 * 15038;
  u = (z2 + z3) * 1136;
  O[1] += u + z2 * 589;
  O[2] += u - z3 * 9222;
  u = (z3 - z2) * 11529;
  O[5] += u - z3 * 6278;
  O[6] += u + z2 * 16154;
  u = (z2 + z4) * -5461;
  O[1] += u;
  O[3] += u + z4 * 8728;
  u = (z2 + z4) * -10217;
  O[4] += u + z4 * 25733;
  O[6] += u;
  u = (z3 + z4) * -11086;
  O[2] += u;
  O[3] += u;
  u = (z4 - z3) * 3363;
  O[4] += u;
  O[5] += u;
  for(int i = 0; i < 8; i++)
    o[i] = E[i] + O[i], o[15 - i] = E[i] - O[i];
}

static const int aan14[64] = {16384, 22725, 21407, 19266, 16384, 12873, 8867, 4520, 22725, 31521, 29692, 26722, 22725, 17855, 12299, 6270, 21407, 29692, 27969, 25172, 21407, 16819, 11585, 5906, 19266, 26722, 25172, 22654, 19266, 15137, 10426, 5315, 16384, 22725, 21407, 19266, 16384, 12873, 8867, 4520, 12873, 17855, 16819, 15137, 12873, 10114, 6967, 3552, 8867, 12299, 11585, 10426, 8867, 6967, 4799, 2446, 4520, 6270, 5906, 5315, 4520, 3552, 2446, 1247};

// AAN IDCT, integer (8-bit constants, truncating) and float flavours
inline void aan8i(const int *s, int d, int *o, int od) {
  auto M = [](int x, int k) { return (x * k) >> 8; };
  int t0 = s[0] + s[4 * d], t1 = s[0] - s[4 * d], t3 = s[2 * d] + s[6 * d], t2 = M(s[2 * d] - s[6 * d], 362) - t3;
  int e0 = t0 + t3, e3 = t0 - t3, e1 = t1 + t2, e2 = t1 - t2;
  int z13 = s[5 * d] + s[3 * d], z10 = s[5 * d] - s[3 * d], z11 = s[1 * d] + s[7 * d], z12 = s[1 * d] - s[7 * d];
  int a7 = z11 + z13, a11 = M(z11 - z13, 362), z5 = M(z10 + z12, 473);
  int a10 = M(z12, 277) - z5, a12 = M(z10, -669) + z5;
  int a6 = a12 - a7, a5 = a11 - a6, a4 = a10 + a5;
  o[0] = e0 + a7;
  o[7 * od] = e0 - a7;
  o[1 * od] = e1 + a6;
  o[6 * od] = e1 - a6;
  o[2 * od] = e2 + a5;
  o[5 * od] = e2 - a5;
  o[4 * od] = e3 + a4;
  o[3 * od] = e3 - a4;
}
inline void aan8i9(const int *s, int d, int *o, int od) { // v9: products are subtracted instead of negated
  auto M = [](int x, int k) { return (x * k) >> 8; };
  int t0 = s[0] + s[4 * d], t1 = s[0] - s[4 * d], t3 = s[2 * d] + s[6 * d], t2 = M(s[2 * d] - s[6 * d], 362) - t3;
  int e0 = t0 + t3, e3 = t0 - t3, e1 = t1 + t2, e2 = t1 - t2;
  int z13 = s[5 * d] + s[3 * d], z10 = s[5 * d] - s[3 * d], z11 = s[1 * d] + s[7 * d], z12 = s[1 * d] - s[7 * d];
  int a7 = z11 + z13, a11 = M(z11 - z13, 362), z5 = M(z10 + z12, 473);
  int a10 = z5 - M(z12, 277), a12 = z5 - M(z10, 669);
  int a6 = a12 - a7, a5 = a11 - a6, a4 = a10 - a5;
  o[0] = e0 + a7;
  o[7 * od] = e0 - a7;
  o[1 * od] = e1 + a6;
  o[6 * od] = e1 - a6;
  o[2 * od] = e2 + a5;
  o[5 * od] = e2 - a5;
  o[3 * od] = e3 + a4;
  o[4 * od] = e3 - a4;
}
inline void aan8f(const float *s, int d, float *o, int od, float bias) {
  const float c4 = 1.414213562f, c2 = 1.847759065f, c26 = 1.082392200f, c62 = 2.613125930f;
  float z = s[0] + bias, t0 = z + s[4 * d], t1 = z - s[4 * d], t3 = s[2 * d] + s[6 * d], t2 = (s[2 * d] - s[6 * d]) * c4;
  t2 -= t3;
  float e0 = t0 + t3, e3 = t0 - t3, e1 = t1 + t2, e2 = t1 - t2;
  float z13 = s[5 * d] + s[3 * d], z10 = s[5 * d] - s[3 * d], z11 = s[1 * d] + s[7 * d], z12 = s[1 * d] - s[7 * d];
  float a7 = z11 + z13, a11 = (z11 - z13) * c4, z5 = (z10 + z12) * c2;
  float p = z12 * c26, r = z10 * c62;
  float a10 = z5 - p, a12 = z5 - r;
  float a6 = a12 - a7, a5 = a11 - a6, a4 = a10 - a5;
  o[0] = e0 + a7;
  o[7 * od] = e0 - a7;
  o[1 * od] = e1 + a6;
  o[6 * od] = e1 - a6;
  o[2 * od] = e2 + a5;
  o[5 * od] = e2 - a5;
  o[3 * od] = e3 + a4;
  o[4 * od] = e3 - a4;
}

// ffmpeg's "simple" IDCT, one dimension; 14-bit constants, the one for 1.0 is off by one
inline void ffs8(const int *s, int d, int *o, int bias) {
  const int W1 = 22725, W2 = 21407, W3 = 19266, W4 = 16383, W5 = 12873, W6 = 8867, W7 = 4520;
  int s1 = s[d], s2 = s[2 * d], s3 = s[3 * d], s5 = s[5 * d], s6 = s[6 * d], s7 = s[7 * d], p = W4 * s[0] + bias, q = W4 * s[4 * d];
  int a0 = p + q + W2 * s2 + W6 * s6, a1 = p - q + W6 * s2 - W2 * s6, a2 = p - q - W6 * s2 + W2 * s6, a3 = p + q - W2 * s2 - W6 * s6;
  int b0 = W1 * s1 + W3 * s3 + W5 * s5 + W7 * s7, b1 = W3 * s1 - W7 * s3 - W1 * s5 - W5 * s7, b2 = W5 * s1 - W1 * s3 + W7 * s5 + W3 * s7, b3 = W7 * s1 - W5 * s3 + W3 * s5 - W1 * s7;
  o[0] = a0 + b0;
  o[7] = a0 - b0;
  o[1] = a1 + b1;
  o[6] = a1 - b1;
  o[2] = a2 + b2;
  o[5] = a2 - b2;
  o[3] = a3 + b3;
  o[4] = a3 - b3;
}

// quantizer step as seen by the transform: the integer AAN variants round the scaled step to 1/4
inline float eff_step(bool fast, int q, int k) {
  if(!fast)
    return float(q);
  int m = (q * aan14[k] + (1 << 11)) >> 12;
  return m ? float(m) * 4096.0f / float(aan14[k]) : 1e6f;
}
inline bool is_fast(int idct) { return idct == IDCT_FAST || idct == IDCT_FAST9; }

// per-table precomputed multipliers
struct DQ {
  int idct;
  int mi[64];
  float mf[64];
  void init(int id, const u16 *q) {
    idct = id;
    static const double aan[8] = {1.0, 1.387039845, 1.306562965, 1.175875602, 1.0, 0.785694958, 0.541196100, 0.275899379};
    for(int i = 0; i < 64; i++) {
      mi[i] = is_fast(id) ? (int(q[i]) * aan14[i] + (1 << 11)) >> 12 : id == IDCT_THOR ? q[i] * 16 : q[i];
      mf[i] = float(double(q[i]) * aan[i >> 3] * aan[i & 7]);
      if(id != IDCT_FLT6)
        mf[i] *= 0.125f;
    }
  }
};

// output conversion: int = the decoder's result, float = the value z with round(z)==result (in sample units)
inline void fin(int &o, int v, int s) { o = v >> s; }
inline void fin(float &o, int v, int s) { o = (float(v) + 0.5f) * (1.0f / float(1 << s)) - 0.5f; }
inline void fint(int &o, int v) { o = v >> 12; }
inline void fint(float &o, int v) { o = float(v >> 12) * (1.0f / 16); }

inline bool is_float(const float *) { return true; }
inline bool is_float(const int *) { return false; }

// IDCT of one block -> unclamped samples (level-shifted to 0..255, int output of THOR: <<4).
// bw,bh: output size (8 or 16 per direction)
template <class T> void idct_block(const DQ &D, const s16 *c, T *o, int bw = 8, int bh = 8) {
  int w[128], t[16], x[64];
  if(bw == 16 || bh == 16) { // IJG v7+ always uses the accurate integer kernel here
    for(int i = 0; i < 64; i++)
      x[i] = c[i] * D.mi[i];
    for(int u = 0; u < 8; u++) {
      if(bh == 16)
        idct16(x + u, 8, t, 1 << 10);
      else
        llm8(x + u, 8, t, llm13, 1 << 10);
      for(int y = 0; y < bh; y++)
        w[y * 8 + u] = t[y] >> 11;
    }
    for(int y = 0; y < bh; y++) {
      if(bw == 16)
        idct16(w + y * 8, 1, t, (1 << 17) + (128 << 18));
      else
        llm8(w + y * 8, 1, t, llm13, (1 << 17) + (128 << 18));
      for(int i = 0; i < bw; i++)
        fin(o[y * bw + i], t[i], 18);
    }
    return;
  }
  switch(D.idct) {
  case IDCT_SLOW:
  case IDCT_STB: {
    const LLM &L = D.idct == IDCT_SLOW ? llm13 : llm12;
    int s1 = L.cb - 2, s2 = L.cb + 5;
    for(int i = 0; i < 64; i++)
      x[i] = c[i] * D.mi[i];
    for(int u = 0; u < 8; u++) {
      llm8(x + u, 8, t, L, 1 << (s1 - 1));
      for(int y = 0; y < 8; y++)
        w[y * 8 + u] = t[y] >> s1;
    }
    for(int y = 0; y < 8; y++) {
      llm8(w + y * 8, 1, t, L, (1 << (s2 - 1)) + (128 << s2));
      for(int i = 0; i < 8; i++)
        fin(o[y * 8 + i], t[i], s2);
    }
  } break;
  case IDCT_THOR: { // rows first, no extra intermediate precision
    for(int i = 0; i < 64; i++)
      x[i] = c[i] * D.mi[i];
    x[0] += 128 << 7;
    for(int y = 0; y < 8; y++) {
      llm8(x + y * 8, 1, t, llm9, 1 << 8);
      for(int i = 0; i < 8; i++)
        w[y * 8 + i] = t[i] >> 9;
    }
    for(int u = 0; u < 8; u++) {
      llm8(w + u, 8, t, llm9, 1 << 11);
      for(int y = 0; y < 8; y++)
        fint(o[y * 8 + u], t[y]);
    }
  } break;
  case IDCT_FF: { // rows first; rows with nothing but DC are scaled exactly
    for(int i = 0; i < 64; i++)
      x[i] = c[i] * D.mi[i];
    x[0] += 128 << 3;
    for(int y = 0; y < 8; y++) {
      const int *a = x + y * 8;
      if(!(a[1] | a[2] | a[3] | a[4] | a[5] | a[6] | a[7])) {
        for(int i = 0; i < 8; i++)
          w[y * 8 + i] = a[0] * 8;
        continue;
      }
      ffs8(a, 1, t, 1 << 10);
      for(int i = 0; i < 8; i++)
        w[y * 8 + i] = t[i] >> 11;
    }
    for(int u = 0; u < 8; u++) {
      ffs8(w + u, 8, t, 16383 * 32);
      for(int y = 0; y < 8; y++)
        fin(o[y * 8 + u], t[y], 20);
    }
  } break;
  case IDCT_FAST:
  case IDCT_FAST9: {
    bool v9 = D.idct == IDCT_FAST9;
    for(int i = 0; i < 64; i++)
      x[i] = c[i] * D.mi[i];
    for(int u = 0; u < 8; u++)
      v9 ? aan8i9(x + u, 8, w + u, 8) : aan8i(x + u, 8, w + u, 8);
    for(int y = 0; y < 8; y++) {
      w[y * 8] += (128 << 5) + (v9 ? 16 : 0);
      v9 ? aan8i9(w + y * 8, 1, t, 1) : aan8i(w + y * 8, 1, t, 1);
      for(int i = 0; i < 8; i++)
        fin(o[y * 8 + i], t[i], 5);
    }
  } break;
  default: {
    float f[64], g[64], r[8];
    for(int i = 0; i < 64; i++)
      f[i] = float(c[i]) * D.mf[i];
    for(int u = 0; u < 8; u++)
      aan8f(f + u, 8, g + u, 8, 0.0f);
    for(int y = 0; y < 8; y++) {
      aan8f(g + y * 8, 1, r, 1, D.idct == IDCT_FLTC ? 128.5f : D.idct == IDCT_FLT9 ? 512.5f : 0.0f);
      for(int i = 0; i < 8; i++) {
        int v;
        if(is_float(o)) {
          o[y * 8 + i] = T(r[i] + (D.idct == IDCT_FLTC ? -0.5f : D.idct == IDCT_FLT9 ? -384.5f : 128.0f));
          if(D.idct == IDCT_FLT6)
            o[y * 8 + i] = T(r[i] * 0.125f + 128);
          continue;
        }
        if(D.idct == IDCT_FLTC)
          v = int(floorf(r[i])); // (int) is exact for non-negative; negatives clamp anyway
        else if(D.idct == IDCT_FLT9)
          v = int(floorf(r[i])) - 384; // v9 biases by RANGE_CENTER, which costs 2 bits of precision
        else if(D.idct == IDCT_FLTS)
          v = int(nearbyintf(r[i])) + 128;
        else
          v = ((int(r[i]) + 4) >> 3) + 128;
        o[y * 8 + i] = T(v);
      }
    }
  }
  }
}

// ---- upsampling --------------------------------------------------------------------------------

// Linear description of the interpolation: output position x of a factor-s upsampler takes
// weight w0 of sample a and 1-w0 of sample b (n = number of source samples)
inline void ups_kernel(int ups, bool horz, int s, int x, int n, int &a, int &b, float &w0) {
  a = x / s;
  b = a;
  w0 = 1;
  if(s == 1 || ups == UPS_REPL || ups == UPS_DCT || (s == 4 && ups != UPS_THOR))
    return;
  int r = x % s;
  b = iclamp(r < s / 2 ? a - 1 : a + 1, 0, n - 1);
  w0 = s == 2 ? (ups == UPS_THOR && horz && (x & 7) == 1 ? 0.8125f : 0.75f) : (r == 0 || r == 3) ? 0.625f : 0.875f;
}

// can this upsampler differ from plain replication for the given geometry?
inline bool ups_interpolates(int ups, int hs, int vs) {
  if(hs * vs == 1 || ups == UPS_REPL)
    return false;
  if(ups == UPS_THOR || ups == UPS_SWF || ups == UPS_SWH)
    return true;
  return hs <= 2 && vs <= 2;
}

// Filter of swscale's generic scaler (bicubic, C=0.6) for enlarging src to dst samples.
// one = sum of the coefficients; rounding errors are carried over to the next coefficient
struct Taps {
  int pos, n;
  int c[8];
};
inline void sws_filter(int src, int dst, int align, int one, Taps *R) {
  typedef long long L;
  const L inc = ((L(src) << 16) + (dst >> 1)) / dst, fone = 1LL << 54, lim = L(0.002 * double(fone));
  if(llabs(inc - 65536) < 10) {
    for(int i = 0; i < dst; i++)
      R[i] = {i, 1, {one}};
    return;
  }
  const int n = max(1, min(5, src - 2));
  // coefficients a[0..15] for output sample i, returns the position of the first one
  auto bicubic = [&](int i, L *a) {
    const L x = inc - 65536 + 2 * inc * i;
    L k = (x - (n - 2) * 65536) / 131072;
    const int pos = int(k);
    for(int j = 0; j < 16; j++)
      a[j] = 0;
    for(int j = 0; j < n; j++, k++) {
      L d = llabs(k * 131072 - x) << 13, d2 = (d * d) >> 30, d3 = (d2 * d) >> 30, C = 10066329, I = 1 << 24;
      a[j] = d < (1LL << 30) ? (12 * I - 6 * C) * d3 + (6 * C - 18 * I) * d2 + 6 * I * (1LL << 30) : d < (1LL << 31) ? -6 * C * d3 + 30 * C * d2 - 48 * C * d + 24 * C * (1LL << 30) : 0;
    }
    return pos;
  };
  int m = 0; // drop negligible coefficients, first on the left (keeping the positions monotonic), then on the right
  for(int i = dst - 1; i >= 0; i--) {
    L a[16], s = 0;
    R[i].pos = bicubic(i, a);
    for(int j = 0; j < n; j++) {
      s += llabs(a[0]);
      if(s > lim || (i < dst - 1 && R[i].pos >= R[i + 1].pos))
        break;
      for(int k = 1; k < n; k++)
        a[k - 1] = a[k];
      a[n - 1] = 0;
      R[i].pos++;
    }
    int k = n;
    s = 0;
    for(int j = n - 1; j > 0; j--) {
      s += llabs(a[j]);
      if(s > lim)
        break;
      k--;
    }
    m = max(m, k);
  }
  if(m == 1 && align == 2)
    align = 1;
  m = (m + align - 1) / align * align;
  for(int i = 0; i < dst; i++) {
    L a[16];
    int &p = R[i].pos;
    const int drop = p - bicubic(i, a);
    for(int j = 0; j < n; j++)
      a[j] = j + drop < n ? a[j + drop] : 0;
    R[i].n = m;
    if(p < 0) {
      for(int j = 1; j < m; j++) {
        int l = max(j + p, 0);
        L v = a[j];
        a[l] += v;
        a[j] -= v;
      }
      p = 0;
    }
    if(p + m > src) {
      int sh = p + min(m - src, 0);
      L acc = 0;
      for(int j = m - 1; j >= 0; j--)
        if(p + j >= src)
          acc += a[j], a[j] = 0;
      for(int j = m - 1; j >= 0; j--)
        a[j] = j < sh ? 0 : a[j - sh];
      p -= sh;
      a[src - 1 - p] += acc;
    }
    L sum = 0, e = 0;
    for(int j = 0; j < m; j++)
      sum += a[j];
    sum = (sum + one / 2) / one;
    if(!sum)
      sum = 1;
    for(int j = 0; j < m; j++) {
      L v = a[j] + e, c = (v >= 0 ? v + (sum >> 1) : v - (sum >> 1)) / sum;
      R[i].c[j] = int(c);
      e = v - c * sum;
    }
  }
}
// UPS_SWF and UPS_SWH: filters for the given image, one output sample
struct SwsUp {
  Taps *h, *v;
  int cx, cy, px, py, cw, ch, half, mode, end; // mode: fractional bits, 0 = rounded to integer
  // th, tv: memory for the filters, P.fw() and P.fh() of them
  void init(const Params &P, Taps *th, Taps *tv) {
    const int W = P.fw(), H = P.fh();
    half = P.ups == UPS_SWH;
    if(half && P.hs < 2)
      fail("unsupported chroma layout");
    h = th;
    v = tv;
    sws_filter(cdiv(W, P.hs), half ? cdiv(W, 2) : W, 4, 1 << 14, h);
    sws_filter(cdiv(H, P.vs), H, 2, 1 << 12, v);
    px = P.px;
    py = P.py;
    cx = px / P.hs;
    cy = py / P.vs;
    cw = P.cw(1);
    ch = P.ch(1);
    mode = half ? (P.color == COL_FFH ? 3 : 0) : 9;
    end = H - 2;
  }
  const Taps &tx(int x) const { return h[half ? (x + px) >> 1 : x + px]; }
  const Taps &ty(int y) const { return v[y + py]; }
  int sx(int i) const { return iclamp(i - cx, 0, cw - 1); } // (only windows need the clamping)
  int sy(int i) const { return iclamp(i - cy, 0, ch - 1); }
  int hor(const int *s, const Taps &t) const {
    int a = 0;
    for(int j = 0; j < t.n; j++)
      a += t.c[j] * s[sx(t.pos + j)];
    return min(a >> 7, 32767);
  }
  template <class F> int ver(const Taps &t, int y, F &&f) const { // f(j) = row j of the filter
    if(mode == 3 && y + py < end) {
      if(t.n == 1)
        return f(0) >> 4;
      int a = 4;
      for(int j = 0; j < t.n; j++)
        a += (t.c[j] * f(j)) >> 16;
      return a;
    }
    int a = mode == 9 ? 1 << 9 : 1 << 18;
    for(int j = 0; j < t.n; j++)
      a += t.c[j] * f(j);
    return mode == 9 ? a >> 10 : iclamp(a >> 19, 0, 255) << mode;
  }
};
static Taps g_taps[2][MAX_SIZE]; // (as g_work: not for threads)

// combinations which don't exist or are not implemented
inline bool valid_model(const Params &P) {
  const int c = P.color, id = color_idct(c);
  const bool sub = P.nc > 1 && P.hs * P.vs > 1;
  if(id >= 0 ? P.idct != id : P.idct == IDCT_THOR && c > COL_RGB)
    return false;
  if((P.ups == UPS_SWF) != (c == COL_FFX) || (c == COL_FFH && P.ups != UPS_SWH) || (P.ups == UPS_SWH && c != COL_FFH && c != COL_FFC))
    return false;
  return !(P.ups == UPS_SWF && !sub) && !(P.ups == UPS_SWH && P.hs < 2) && !(P.ups == UPS_THOR && P.idct != IDCT_THOR);
}

// one output sample of the integer interpolating upsamplers (UPS_IJG, UPS_STB with hs,vs<=2)
template <class T> inline int ups_at(int ups, int hs, int vs, const T &C, int cw, int ch, int x, int y) {
  int sx = x / hs, sy = y / vs, ox = hs == 1 ? sx : sx + ((x & 1) ? 1 : -1), oy = iclamp(vs == 1 ? sy : sy + ((y & 1) ? 1 : -1), 0, ch - 1);
  const int *n = C.row(sy), *f = C.row(oy);
  bool e = ox < 0 || ox >= cw;
  if(hs == 1)
    return vs == 1 ? n[sx] : (3 * n[sx] + f[sx] + (ups == UPS_STB ? 2 : (y & 1) ? 2 : 1)) >> 2;
  if(vs == 1) {
    if(e)
      return n[sx];
    if(ups == UPS_STB)
      return x == 2 * cw - 2 ? (3 * n[sx - 1] + n[sx] + 2) >> 2 : (3 * n[sx] + n[ox] + 2) >> 2;
    return (3 * n[sx] + n[ox] + ((x & 1) ? 2 : 1)) >> 2;
  }
  int a = 3 * n[sx] + f[sx];
  if(e)
    return ups == UPS_STB ? (a + 2) >> 2 : (4 * a + ((x & 1) ? 7 : 8)) >> 4;
  return (3 * a + 3 * n[ox] + f[ox] + (ups == UPS_STB ? 8 : (x & 1) ? 7 : 8)) >> 4;
}

// C: component samples (clamped, except THOR), cw x ch significant; U: W x H output
inline void upsample(const Params &P, const Plane &C, int cw, int ch, Plane &U) {
  const int W = P.W, H = P.H, hs = P.hs, vs = P.vs;
  int ups = P.ups;
  U.init(W, H);
  if(hs * vs == 1) {
    for(int y = 0; y < H; y++)
      memcpy(U.row(y), C.row(y), W * sizeof(int));
    return;
  }
  if(!ups_interpolates(ups, hs, vs) || (ups == UPS_IJG && hs == 2 && cw <= 2))
    ups = UPS_REPL;
  if(ups == UPS_REPL || ups == UPS_DCT) {
    int rh = P.rh(), rv = P.rv();
    for(int y = 0; y < H; y++) {
      const int *s = C.row(y / rv);
      int *d = U.row(y);
      for(int x = 0; x < W; x++)
        d[x] = s[x / rh];
    }
    return;
  }
  if(ups == UPS_SWF || ups == UPS_SWH) {
    SwsUp S;
    S.init(P, g_taps[0], g_taps[1]);
    const int st = S.half ? 2 : 1;
    Plane &T = g_work.T;
    T.init(W, ch);
    parfor(ch, [&](int y) {
      const int *s = C.row(y);
      int *d = T.row(y);
      for(int x = 0; x < W; x++)
        d[x] = st == 2 && ((x + P.px) & 1) && x ? d[x - 1] : S.hor(s, S.tx(x));
    });
    parfor(H, [&](int y) {
      const Taps &t = S.ty(y);
      const int *r[8];
      for(int j = 0; j < t.n; j++)
        r[j] = T.row(S.sy(t.pos + j));
      int *d = U.row(y);
      for(int x = 0; x < W; x++)
        d[x] = S.ver(t, y, [&](int j) { return r[j][x]; });
    });
    return;
  }
  auto X = [cw](int x) { return iclamp(x, 0, cw - 1); };
  parfor(cdiv(H, 16), [&](int yb) {
    int tb[MAX_SIZE], *tmp = tb + 1;
    for(int y = yb * 16; y < min(H, yb * 16 + 16); y++) {
      int sy = y / vs, ry = y % vs, fy = iclamp(vs == 1 ? sy : ry < vs / 2 ? sy - 1 : sy + 1, 0, ch - 1);
      const int *n = C.row(sy), *f = C.row(fy);
      int *d = U.row(y);
      if(ups == UPS_THOR) {                                  // vertical first, then horizontal, both with alternating rounding
        for(int i = -1; i <= cw; i++) {                      // replicated edge columns round with their own parity
          int x = X(i), odd = hs == 1 ? i & 1 : (i + 1) & 1; // column parity inside the reference's 8x8 work buffer
          if(vs == 1)
            tmp[i] = n[x];
          else if(vs == 2)
            tmp[i] = (f[x] + 3 * n[x] + ((ry == 0) ^ odd ? 2 : 1)) >> 2;
          else {
            static const int wt[4] = {3, 1, 1, 3}, rb[4] = {4, 3, 4, 4};
            int a = wt[ry], r = rb[ry];
            if(odd)
              r = 7 - r;
            tmp[i] = (a * f[x] + (8 - a) * n[x] + r) >> 3;
          }
        }
        for(int x = 0; x < W; x++) {
          int s = x / hs, r = x % hs;
          if(hs == 1)
            d[x] = tmp[x];
          else if(hs == 2) { // the reference filters in place: column 1 of each block sees filtered column 2
            int v = !r ? tmp[s - 1] : (x & 7) == 1 ? (tmp[s] + 3 * tmp[s + 1] + 2) >> 2 : tmp[s + 1];
            d[x] = (v + 3 * tmp[s] + (r ? 1 : 2)) >> 2;
          } else {
            static const int wt[4] = {3, 1, 1, 3};
            int a = wt[r];
            d[x] = (a * tmp[r < 2 ? s - 1 : s + 1] + (8 - a) * tmp[s] + ((r & 1) ? 1 : 2)) >> 3;
          }
        }
      } else if(ups == UPS_IJG) {
        if(hs == 1) {
          int b = ry ? 2 : 1;
          for(int x = 0; x < W; x++)
            d[x] = (3 * n[x] + f[x] + b) >> 2;
        } else if(vs == 1)
          for(int x = 0; x < W; x++) {
            int s = x >> 1;
            int e = s + ((x & 1) ? 1 : -1);
            d[x] = e < 0 || e >= cw ? n[s] : (3 * n[s] + n[e] + ((x & 1) ? 2 : 1)) >> 2;
          }
        else {
          for(int x = 0; x < cw; x++)
            tmp[x] = 3 * n[x] + f[x];
          for(int x = 0; x < W; x++) {
            int s = x >> 1;
            d[x] = (3 * tmp[s] + tmp[X(s + ((x & 1) ? 1 : -1))] + ((x & 1) ? 7 : 8)) >> 4;
          }
        }
      } else { // stb_image
        if(hs == 1)
          for(int x = 0; x < W; x++)
            d[x] = (3 * n[x] + f[x] + 2) >> 2;
        else if(vs == 1)
          for(int x = 0; x < W; x++) {
            int s = x >> 1, e = s + ((x & 1) ? 1 : -1);
            d[x] = e < 0 || e >= cw ? n[s] : (x == 2 * cw - 2) ? (3 * n[s - 1] + n[s] + 2) >> 2 : (3 * n[s] + n[e] + 2) >> 2;
          }
        else {
          for(int x = 0; x < cw; x++)
            tmp[x] = 3 * n[x] + f[x];
          for(int x = 0; x < W; x++) {
            int s = x >> 1, e = s + ((x & 1) ? 1 : -1);
            d[x] = e < 0 || e >= cw ? (tmp[s] + 2) >> 2 : (3 * tmp[s] + tmp[e] + 8) >> 4;
          }
        }
      }
    }
  });
}

// ---- colour conversion ---------------------------------------------------------------------------

struct ColorTab {
  int rr[256], bb[256], gr[256], gb[256];
};
static const struct ColorTabs {
  ColorTab t[6];
  ColorTabs() {
    for(int i = 0; i < 256; i++) {
      int x = i - 128;
      for(int k = 0; k < 2; k++) {
        t[k].rr[i] = (91881 * x + 32768) >> 16;
        t[k].bb[i] = (116130 * x + 32768) >> 16;
        t[k].gr[i] = -46802 * x;
        t[k].gb[i] = (k ? -22553 : -22554) * x + 32768;
      }
      t[2].rr[i] = x * (5743 << 8);
      t[2].bb[i] = x * (7258 << 8);
      t[2].gr[i] = x * -(2925 << 8);
      t[2].gb[i] = int(u32(x * -(1410 << 8)) & 0xffff0000u);
      // swscale: 13-bit constants; products truncated one by one, or exact sums, or tables indexed with a truncated offset
      t[3].rr[i] = (x * 8 * 11485) >> 16;
      t[3].bb[i] = (x * 8 * 14516) >> 16;
      t[3].gr[i] = ((x * 8 * -5850) >> 16) * 65536;
      t[3].gb[i] = ((x * 8 * -2819) >> 16) * 65536;
      t[4].rr[i] = (x * 8 * 11485 + 32768) >> 16;
      t[4].bb[i] = (x * 8 * 14516 + 32768) >> 16;
      t[4].gr[i] = x * 8 * -5850;
      t[4].gb[i] = x * 8 * -2819 + 32768;
      auto tab = [i](int k) { return ((i * k) >> 16) - (k >> 9); };
      t[5].rr[i] = tab(91880);
      t[5].bb[i] = tab(116129);
      t[5].gr[i] = tab(-46801) * 65536;
      t[5].gb[i] = tab(-22553) * 65536;
    }
  }
} color_tabs;
// index of the integer colour transforms
inline int color_index(int color) { return color == COL_YCC6 ? 0 : color == COL_YCC9 ? 1 : color == COL_STB ? 2 : 3 + color - COL_FFS; }
inline const ColorTab &color_tab(int color) { return color_tabs.t[color_index(color)]; }

// unclamped RGB; (wraps around like the original for extreme values of COL_FFX)
inline void ycc2rgb(int color, const ColorTab &T, int y, int cb, int cr, int *o) {
  if(color == COL_THOR || color == COL_FFX) {
    const int f = color == COL_THOR ? 4 : 9;
    if(f == 9)
      y *= 512;
    cb -= 128 << f;
    cr -= 128 << f;
    y = y * 8192 + (1 << (12 + f));
    f == 4 ? (o[0] = (y + cr * 11485) >> 17, o[1] = (y - cb * 2819 - cr * 5850) >> 17, o[2] = (y + cb * 14516) >> 17) : (o[0] = (y + cr * 11485) >> 22, o[1] = (y - cb * 2819 - cr * 5850) >> 22, o[2] = (y + cb * 14516) >> 22);
  } else if(color == COL_FFH) {
    cb -= 128 << 3;
    cr -= 128 << 3;
    o[0] = y + ((cr * 11485) >> 16);
    o[1] = y + ((cb * -2819) >> 16) + ((cr * -5850) >> 16);
    o[2] = y + ((cb * 14516) >> 16);
  } else if(color == COL_STB) {
    y = (y << 20) + (1 << 19);
    o[0] = (y + T.rr[cr]) >> 20;
    o[1] = (y + T.gr[cr] + T.gb[cb]) >> 20;
    o[2] = (y + T.bb[cb]) >> 20;
  } else {
    o[0] = y + T.rr[cr];
    o[1] = y + ((T.gr[cr] + T.gb[cb]) >> 16);
    o[2] = y + T.bb[cb];
  }
}

// ---- whole-image prediction ------------------------------------------------------------------------

// component samples as they leave the IDCT stage (clamped to 0..255 unless THOR)
inline void decode_plane(const Params &P, int c, const Coefs &K, Plane &C) {
  int w = P.ibw(c), h = P.ibh(c), bw = P.bw(c), bh = P.bh(c);
  C.init(bw * w, bh * h);
  DQ D;
  D.init(c && P.ups == UPS_DCT && P.hs * P.vs > 1 ? int(IDCT_SLOW) : P.idct, P.q[c]);
  parfor(bh, [&](int by) {
    int o[256];
    for(int bx = 0; bx < bw; bx++) {
      idct_block(D, K.at(bx, by), o, w, h);
      for(int y = 0; y < h; y++) {
        int *d = C.row(by * h + y) + bx * w;
        for(int x = 0; x < w; x++)
          d[x] = P.idct == IDCT_THOR ? o[y * w + x] : iclamp(o[y * w + x], 0, 255);
      }
    }
  });
}

// full-resolution component planes -> interleaved RGB (or gray) samples
inline void render(const Params &P, const Plane *U, Buf<byte> &rgb) {
  rgb.resize(size_t(P.W) * P.H * P.nc);
  int fb = idct_frac(P.idct), rb = fb ? 8 : 0;
  const ColorTab *T = P.color >= COL_YCC6 && !chroma_frac(P.color) ? &color_tab(P.color) : nullptr;
  parfor(P.H, [&](int y) {
    byte *d = &rgb[size_t(y) * P.W * P.nc];
    if(P.color <= COL_RGB) {
      for(int c = 0; c < P.nc; c++) {
        const int *s = U[c].row(y);
        for(int x = 0; x < P.W; x++)
          d[x * P.nc + c] = iclamp((s[x] + rb) >> fb, 0, 255);
      }
      return;
    }
    const int *a = U[0].row(y), *b = U[1].row(y), *r = U[2].row(y);
    static const ColorTab dummy{};
    if(P.tail(y)) {
      const ColorTab &C = color_tab(COL_FFC);
      const int f = chroma_frac(P.color);
      for(int x = 0; x < P.W; x++, d += 3) {
        int o[3];
        ycc2rgb(COL_FFC, C, a[x], b[x] >> f, r[x] >> f, o);
        for(int c = 0; c < 3; c++)
          d[c] = iclamp(o[c], 0, 255);
      }
      return;
    }
    for(int x = 0; x < P.W; x++, d += 3) {
      int o[3];
      ycc2rgb(P.color, T ? *T : dummy, a[x], b[x], r[x], o);
      for(int c = 0; c < 3; c++)
        d[c] = iclamp(o[c], 0, 255);
    }
  });
}

inline void predict(const Params &P, const Coefs *K, Buf<byte> &rgb) {
  Plane *U = g_work.U, &C = g_work.C;
  for(int c = 0; c < P.nc; c++) {
    decode_plane(P, c, K[c], c ? C : U[0]);
    if(c)
      upsample(P, C, P.cw(c), P.ch(c), U[c]);
  }
  // luma plane is padded to whole blocks; row() stride follows its own width
  render(P, U, rgb);
}
