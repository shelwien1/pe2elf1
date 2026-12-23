// rnn.inc - the recurrent GSTT cell of PLAN.md (R-GSTT), the main model.
//
// Per segment a small GRU is trained on the segment and stored with it:
//     x  = E[previous symbol]                     (embedding, tied with the output)
//     z  = sig(Wz [x;h] + bz),  r = sig(Wr [x;h] + br)
//     c  = tanh(Wc [x; r*h] + bc),  h' = h + z*(c-h)
//     y  = Q(O h'),  logits = E y + bo            -> restricted softmax
// Weights are integers times a learned per-tensor step; activations are
// integers: pre-activations at 1/32 in [-8,8), sigmoid at 1/256, tanh and the
// state at 1/128.  The decoder runs RnnInt::Step, integer only (fixed-point
// multipliers stored with the model, lookup tables in this file), so encoder
// and decoder agree bit for bit on any compiler.  The trainer simulates the
// same arithmetic in float (fake quantization, straight-through gradients)
// and minimizes data bits + model bits (two-sided geometric code per matrix).
//
// Segments are coded as independent lanes (chunks): every lane starts from the
// stored initial state, so lanes decode in parallel.

static const short kSigT[512] = {
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2,
  2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
  4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 7, 7, 7, 7,
  8, 8, 8, 8, 8, 9, 9, 9, 10, 10, 10, 10, 11, 11, 11, 12, 12, 13, 13, 13, 14, 14, 15, 15,
  15, 16, 16, 17, 17, 18, 18, 19, 19, 20, 21, 21, 22, 22, 23, 24, 24, 25, 26, 27, 27, 28, 29, 30,
  31, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 46, 47, 48, 49, 50, 52, 53, 54, 56,
  57, 58, 60, 61, 63, 64, 66, 67, 69, 70, 72, 74, 75, 77, 79, 80, 82, 84, 86, 87, 89, 91, 93, 95,
  97, 99, 100, 102, 104, 106, 108, 110, 112, 114, 116, 118, 120, 122, 124, 126, 128, 130, 132, 134, 136, 138, 140, 142,
  144, 146, 148, 150, 152, 154, 156, 157, 159, 161, 163, 165, 167, 169, 170, 172, 174, 176, 177, 179, 181, 182, 184, 186,
  187, 189, 190, 192, 193, 195, 196, 198, 199, 200, 202, 203, 204, 206, 207, 208, 209, 210, 212, 213, 214, 215, 216, 217,
  218, 219, 220, 221, 222, 223, 224, 225, 225, 226, 227, 228, 229, 229, 230, 231, 232, 232, 233, 234, 234, 235, 235, 236,
  237, 237, 238, 238, 239, 239, 240, 240, 241, 241, 241, 242, 242, 243, 243, 243, 244, 244, 245, 245, 245, 246, 246, 246,
  246, 247, 247, 247, 248, 248, 248, 248, 248, 249, 249, 249, 249, 250, 250, 250, 250, 250, 250, 251, 251, 251, 251, 251,
  251, 252, 252, 252, 252, 252, 252, 252, 252, 253, 253, 253, 253, 253, 253, 253, 253, 253, 253, 253, 254, 254, 254, 254,
  254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
  255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
  256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256,
  256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256, 256,
  256, 256, 256, 256, 256, 256, 256, 256,
};
static const short kTanhT[512] = {
  -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128,
  -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128,
  -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128,
  -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128,
  -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128,
  -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128,
  -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -128, -127, -127, -127, -127, -127, -127, -127, -127, -127, -127, -127,
  -127, -127, -127, -127, -127, -127, -126, -126, -126, -126, -126, -126, -126, -126, -126, -125, -125, -125, -125, -125, -124, -124, -124, -124,
  -123, -123, -123, -122, -122, -122, -121, -121, -120, -120, -120, -119, -118, -118, -117, -117, -116, -115, -114, -113, -113, -112, -111, -110,
  -109, -107, -106, -105, -104, -102, -101, -99, -97, -96, -94, -92, -90, -88, -86, -84, -81, -79, -76, -74, -71, -68, -65, -62,
  -59, -56, -53, -49, -46, -42, -39, -35, -31, -28, -24, -20, -16, -12, -8, -4, 0, 4, 8, 12, 16, 20, 24, 28,
  31, 35, 39, 42, 46, 49, 53, 56, 59, 62, 65, 68, 71, 74, 76, 79, 81, 84, 86, 88, 90, 92, 94, 96,
  97, 99, 101, 102, 104, 105, 106, 107, 109, 110, 111, 112, 113, 113, 114, 115, 116, 117, 117, 118, 118, 119, 120, 120,
  120, 121, 121, 122, 122, 122, 123, 123, 123, 124, 124, 124, 124, 125, 125, 125, 125, 125, 126, 126, 126, 126, 126, 126,
  126, 126, 126, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127,
  127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127,
  127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127,
  127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127,
  127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127,
  127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127,
  127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127,
  127, 127, 127, 127, 127, 127, 127, 127,
};

enum { RNN_F = 24, RNN_MAXH = 512, RNN_MAXE = 256 };
enum { RT_E, RT_ZX, RT_RX, RT_CX, RT_ZH, RT_RH, RT_CH, RT_O,   // matrices
       RT_ZB, RT_RB, RT_CB, RT_OB, RT_S0, RT_N };              // vectors
static INLINE bool RtMatrix(int k) { return k<=RT_O; }
static INLINE int RtLim(int k) { return RtMatrix(k) ? 127 : (k==RT_S0 ? 128 : 32767); }

struct RnnCfg { int A = 0, e = 32, h = 80; };

static void RnnShape(const RnnCfg& c, int k, int& rows, int& cols) {
  rows = 1;
  switch( k ) {
    case RT_E: rows = c.A+1; cols = c.e; break;
    case RT_ZX: case RT_RX: case RT_CX: rows = c.h; cols = c.e; break;
    case RT_ZH: case RT_RH: case RT_CH: rows = c.h; cols = c.h; break;
    case RT_O: rows = c.e; cols = c.h; break;
    case RT_OB: cols = c.A; break;
    default: cols = c.h; break;
  }
}
static INLINE int RnnSize(const RnnCfg& c, int k) { int r, cl; RnnShape(c, k, r, cl); return r*cl; }

// floor(v / 2^s) for either sign
static INLINE long long FloorShift(long long v, int s) { return v>=0 ? v>>s : ~((~v)>>s); }
static INLINE int Clamp(long long v, int lo, int hi) { return v<lo ? lo : (v>hi ? hi : int(v)); }

// One lane's frequencies from logits in 1/16 bit: 2^20 * 2^-(max-z)/16, plus 1.
static INLINE uint RnnFreqs(const int* z, int na, uint* f) {
  int zmax = z[0];
  for( int i = 1; i<na; i++ ) zmax = std::max(zmax, z[i]);
  uint tot = 0;
  for( int i = 0; i<na; i++ ) tot += f[i] = ExpFreq(zmax-z[i]);
  return tot;
}

// Dot products of int16 vectors, n a multiple of 16, summed in int32.  The
// network's products are below 2^15 and its sums below 2^24, so this is the
// int arithmetic of the scalar loop, to the bit; pmaddwd does 16 products per
// instruction where 32-bit multiplies do 8.  Dot4: four rows of W (stride ws)
// against one vector.
static INLINE int Dot16(const int16_t* a, const int16_t* b, int n) {
#if defined(__AVX2__)
  __m256i acc = _mm256_setzero_si256();
  for( int j = 0; j<n; j += 16 )
    acc = _mm256_add_epi32(acc, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(a+j)),
                                                  _mm256_loadu_si256((const __m256i*)(b+j))));
  __m128i s = _mm_add_epi32(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
  s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0x4E));
  s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1));
  return _mm_cvtsi128_si32(s);
#else
  int s = 0;
  for( int j = 0; j<n; j++ ) s += a[j]*b[j];
  return s;
#endif
}
static INLINE void Dot4(const int16_t* W, int ws, const int16_t* v, int n, int* out) {
#if defined(__AVX2__)
  __m256i a0 = _mm256_setzero_si256(), a1 = a0, a2 = a0, a3 = a0;
  for( int j = 0; j<n; j += 16 ) {
    const __m256i x = _mm256_loadu_si256((const __m256i*)(v+j));
    a0 = _mm256_add_epi32(a0, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(W+j)), x));
    a1 = _mm256_add_epi32(a1, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(W+ws+j)), x));
    a2 = _mm256_add_epi32(a2, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(W+2*ws+j)), x));
    a3 = _mm256_add_epi32(a3, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(W+3*ws+j)), x));
  }
  // the four rows' sums, lanes 0..3
  const __m256i s01 = _mm256_hadd_epi32(a0, a1), s23 = _mm256_hadd_epi32(a2, a3);
  const __m256i s = _mm256_hadd_epi32(s01, s23);
  const __m128i r = _mm_add_epi32(_mm256_castsi256_si128(s), _mm256_extracti128_si256(s, 1));
  _mm_storeu_si128((__m128i*)out, r);
#else
  for( int k = 0; k<4; k++ ) out[k] = Dot16(W+k*ws, v, n);
#endif
}
// rows of W against v, 4 at a time (rows a multiple of 4, or the rest singly)
static INLINE void MatVec16(const int16_t* W, int rows, int cols, const int16_t* v, int* out) {
  int i = 0;
  for( ; i+4<=rows; i += 4 ) Dot4(W+size_t(i)*cols, cols, v, cols, out+i);
  for( ; i<rows; i++ ) out[i] = Dot16(W+size_t(i)*cols, v, cols);
}

// ---------------------------------------------------------------------------
// The stored, integer network
// ---------------------------------------------------------------------------
struct RnnInt {
  RnnCfg c;
  std::vector<int> t[RT_N];
  long long Mx[3] = {}, Mh[3] = {}, Mb[3] = {}, My = 0, Ml = 0, Mob = 0;
  // the matrices as int16 for Step (Prep): WX[3] h x e, WH[3] h x h, O e x h,
  // E (A+1) x e
  std::vector<int16_t> q16;
  size_t oWX[3] = {}, oWH[3] = {}, oO = 0, oE = 0;

  void Prep() {
    q16.clear();
    auto put = [&](int k) { size_t o = q16.size(); for( int v : t[k] ) q16.push_back(int16_t(v)); return o; };
    for( int g = 0; g<3; g++ ) { oWX[g] = put(RT_ZX+g); oWH[g] = put(RT_ZH+g); }
    oO = put(RT_O);
    oE = put(RT_E);
  }

  // One step of one lane: hs (h values in [-128,127]) is the state, sym the
  // previous symbol (A at the start of a lane); hs advances, logit[0..A) are
  // the next symbol's logits in 1/16 bit.  Prep() first.
  void Step(int* hs, int sym, int* logit) const {
    const int e = c.e, h = c.h, A = c.A;
    const int16_t* Q = q16.data();
    const int16_t* x = Q+oE+size_t(sym)*e;
    ALIGN(32) int16_t hv[RNN_MAXH], rv[RNN_MAXH], yv[RNN_MAXE];
    int z[RNN_MAXH], r[RNN_MAXH], cc[RNN_MAXH], ax[RNN_MAXH], ah[RNN_MAXH], a[256];
    const long long half = 1ll<<(RNN_F-1);
    for( int j = 0; j<h; j++ ) hv[j] = int16_t(hs[j]);
    for( int g = 0; g<3; g++ ) {
      const int* B = t[RT_ZB+g].data();
      int* out = g==0 ? z : (g==1 ? r : cc);
      MatVec16(Q+oWX[g], h, e, x, ax);
      MatVec16(Q+oWH[g], h, h, g<2 ? hv : rv, ah);
      for( int i = 0; i<h; i++ ) {
        const int P = Clamp(FloorShift(Mx[g]*ax[i]+Mh[g]*ah[i]+Mb[g]*B[i]+half, RNN_F), -256, 255);
        out[i] = g<2 ? kSigT[P+256] : kTanhT[P+256];
      }
      if( g==1 )
        for( int j = 0; j<h; j++ ) rv[j] = int16_t(FloorShift(r[j]*hs[j]+128, 8));
    }
    for( int i = 0; i<h; i++ ) {
      hs[i] = (int)FloorShift((256-z[i])*hs[i]+z[i]*cc[i]+128, 8);
      hv[i] = int16_t(hs[i]);
    }
    MatVec16(Q+oO, e, h, hv, a);
    for( int i = 0; i<e; i++ ) yv[i] = int16_t(Clamp(FloorShift(My*a[i]+half, RNN_F), -256, 255));
    MatVec16(Q+oE, A, e, yv, a);
    const int* OB = t[RT_OB].data();
    for( int k = 0; k<A; k++ )
      logit[k] = Clamp(FloorShift(Ml*a[k]+Mob*OB[k]+half, RNN_F), -(1<<24), 1<<24);
  }
  void Start(int* hs) const { for( int i = 0; i<c.h; i++ ) hs[i] = t[RT_S0][i]; }

  bool Valid() const {
    if( c.A<1 || c.A>256 || c.e<16 || c.e>RNN_MAXE || c.e%16 || c.h<16 || c.h>RNN_MAXH || c.h%16 ) return false;
    for( int k = 0; k<RT_N; k++ ) {
      if( (int)t[k].size()!=RnnSize(c, k) ) return false;
      for( int v : t[k] ) if( v<-RtLim(k) || v>RtLim(k) ) return false;
    }
    const long long lim = 1ll<<31;
    const long long* ms[] = {Mx, Mh, Mb};
    for( auto m : ms ) for( int g = 0; g<3; g++ ) if( m[g]<-lim || m[g]>lim ) return false;
    for( long long m : {My, Ml, Mob} ) if( m<-lim || m>lim ) return false;
    return true;
  }

  void Write(Wr& w) const;
  bool Read(Rd& r, int A);
};

// Adaptive bit for the weight stream: P(0) in 15 bits, rate 1/(n+1.5) for
// the first 255 uses, then 1/256 (the statistics of a tensor do not drift).
struct RnnBit {
  uint p = SCALE/2, n = 0;
  INLINE int Code(Rangecoder& rc, int bit) {
    bit = rc.rc_BProcess(std::min(std::max(p, 32u), uint(SCALE-32)), bit);
    const int t = bit ? 0 : SCALE, d = n<255 ? int(131072/(2*n+3)) : 256;
    p = uint(int(p)+(((t-int(p))*d)>>16));
    if( n<255 ) n++;
    return bit;
  }
};

// Weight stream: per tensor, zero?, sign, then the magnitude in unary up to
// 24 (one adaptive bit per step: the tensor's histogram, learned), larger
// ones escaped in Elias-gamma form.  On trained nets this codes within 0.2%
// of the best two-sided geometric fit; neighbour contexts did not help.
struct RnnWCoder {
  enum { CAP = 24 };
  RnnBit zero[RT_N], sign[RT_N], un[RT_N][CAP], esc[RT_N][32];
  int Code(Rangecoder& rc, int k, int v) {
    if( zero[k].Code(rc, v==0) ) return 0;
    const int s = sign[k].Code(rc, v<0);
    const int m = abs(v);
    int x = 1;
    while( x<CAP && un[k][x].Code(rc, m>x) ) x++;
    if( x==CAP ) {
      const int r = std::max(1, m-CAP+1);   // (decoding: m is 0, r unused)
      int nb = 0;
      while( (r>>(nb+1)) ) nb++;
      int b = 0;
      while( b<20 && esc[k][b].Code(rc, nb>b) ) b++;   // magnitudes stay below 2^15
      int y = 1;
      for( int i = b-1; i>=0; i-- ) y = 2*y+(int)rc.rc_BProcess(SCALE/2, (r>>i)&1);
      x = y+CAP-1;
    }
    return s ? -x : x;
  }
};

void RnnInt::Write(Wr& w) const {
  w.u8(c.e/16); w.u8(c.h/16);
  const long long* ms[] = {Mx, Mh, Mb};
  for( auto m : ms ) for( int g = 0; g<3; g++ ) w.svar(m[g]);
  w.svar(My); w.svar(Ml); w.svar(Mob);
  std::unique_ptr<RnnWCoder> wc(new RnnWCoder);
  std::vector<byte> st;
  Rangecoder rc;
  rc.StartEncode(&st);
  for( int k = 0; k<RT_N; k++ )
    for( int v : t[k] ) wc->Code(rc, k, v);
  rc.FinishEncode();
  w.var(st.size());
  w.put(st);
}

bool RnnInt::Read(Rd& r, int A) {
  c.A = A; c.e = r.u8()*16; c.h = r.u8()*16;
  if( c.e<16 || c.e>RNN_MAXE || c.h<16 || c.h>RNN_MAXH ) return false;
  long long* ms[] = {Mx, Mh, Mb};
  for( auto m : ms ) for( int g = 0; g<3; g++ ) m[g] = r.svar();
  My = r.svar(); Ml = r.svar(); Mob = r.svar();
  const size_t len = r.var();
  const byte* p = r.take(len);
  std::unique_ptr<RnnWCoder> wc(new RnnWCoder);
  Rangecoder rc;
  rc.StartDecode(p, p+len);
  for( int k = 0; k<RT_N; k++ ) {
    t[k].resize(RnnSize(c, k));
    for( int& v : t[k] ) { v = wc->Code(rc, k, 0); if( abs(v)>32767 ) return false; }
  }
  if( !Valid() ) return false;
  Prep();
  return true;
}

// ---------------------------------------------------------------------------
// Training
// ---------------------------------------------------------------------------
struct RnnOpt {
  int h = 80, e = 32, T = 32, epochs = 300, verbose = 1;
  float lr = 1.2e-2f;
  double lam = 1.0;
  float ema = 0.998f;      // average of the latents over the last 20% of the steps (0: off)
  qword seed = 1;
  // the optimizer of the weights: Adam (newton 0), or coder0's ParamUpdater
  // (sh_pupdater.inc): per window D = clip(mD*D + g, dclip), R = clamp(mR*R
  // + F, 0, rclip) from r0, step = clip(nw*D/(R+inc), smax), the step and its
  // limit scaled by the learning-rate schedule (0..1).  F is the empirical
  // Fisher information per target, from the per-lane window gradients.  The
  // defaults are tuned on 250 KB of book1 and of wcc386, 40 epochs.
  // AdamW: decoupled weight decay, th -= lr*Wd(k)*th before the Adam step:
  // wdt[k] for tensor RT_k where it is set (>= 0), else wd on the tensors in
  // wdm (bit k: tensor RT_k; default the matrices).  0.03: book1 -0.24%,
  // wcc386 -1.8% at 300 epochs (0.01-0.1 all gain at 100).
  float wd = 0.03f;
  int wdm = 0xFF;
  float wdt[RT_N] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
  float Wd(int k) const { return wdt[k]>=0 ? wdt[k] : ((wdm>>k&1) ? wd : 0.0f); }
  int newton = 0;
  float nw = 3.84f, inc = 1.5625e-11f, smax = 0.012f, mD = 0.8f, mR = 0.99f, dclip = 1e30f, rclip = 1e30f, r0 = 0;
};

// out[i] = (acc ? out[i] : bias[i]) + sum_j W[i][j]*in[j]
static void RMatVec(const float* W, int rows, int cols, const v16f* in, const float* bias, v16f* out, bool acc) {
  int i = 0;
  for( ; i+8<=rows; i += 8 ) {
    v16f a[8];
    for( int k = 0; k<8; k++ ) a[k] = acc ? out[i+k] : vset(bias ? bias[i+k] : 0.0f);
    const float* w = W+size_t(i)*cols;
    for( int j = 0; j<cols; j++ ) {
      const v16f x = in[j];
      a[0] += w[j]*x; a[1] += w[cols+j]*x; a[2] += w[2*cols+j]*x; a[3] += w[3*cols+j]*x;
      a[4] += w[4*cols+j]*x; a[5] += w[5*cols+j]*x; a[6] += w[6*cols+j]*x; a[7] += w[7*cols+j]*x;
    }
    for( int k = 0; k<8; k++ ) out[i+k] = a[k];
  }
  for( ; i<rows; i++ ) {
    v16f a = acc ? out[i] : vset(bias ? bias[i] : 0.0f);
    const float* w = W+size_t(i)*cols;
    for( int j = 0; j<cols; j++ ) a += w[j]*in[j];
    out[i] = a;
  }
}

// dW[i][j] += sum_t sum_lanes A[i*as+t] * B[j*bs+t]   (cols a multiple of 16)
// dW[i][j] += sum over lanes and t of A[i][t]*B[j][t]; with dW2, also
// dW2[i][j] += sum over lanes of (sum over t)^2; with dL, dL[i][j] += the
// per-lane sums instead
static void ROuterAcc(float* dW, int rows, int cols, const v16f* A, int as, const v16f* B, int bs, int T,
                      float* dW2 = 0, v16f* dL = 0) {
  for( int i = 0; i<rows; i++ ) {
    const v16f* a = A+size_t(i)*as;
    for( int j = 0; j<cols; j += 16 ) {
      v16f acc[16];
      for( int k = 0; k<16; k++ ) acc[k] = vset(0.0f);
      for( int t = 0; t<T; t++ ) {
        const v16f av = a[t];
        const v16f* b = B+size_t(j)*bs+t;
        for( int k = 0; k<16; k++ ) acc[k] += av*b[size_t(k)*bs];
      }
      if( dL ) {
        for( int k = 0; k<16; k++ ) dL[size_t(i)*cols+j+k] += acc[k];
        continue;
      }
      const v16f s = hsum16(acc);
      float* d = dW+size_t(i)*cols+j;
      for( int k = 0; k<16; k++ ) d[k] += s[k];
      if( dW2 ) {
        for( int k = 0; k<16; k++ ) acc[k] *= acc[k];
        const v16f q = hsum16(acc);
        float* d2 = dW2+size_t(i)*cols+j;
        for( int k = 0; k<16; k++ ) d2[k] += q[k];
      }
    }
  }
}

static INLINE v16f vfloorf(v16f x) {
  v16i i = __builtin_convertvector(x, v16i);
  i += (__builtin_convertvector(i, v16f)>x);
  return __builtin_convertvector(i, v16f);
}
static INLINE v16f vgather(const float* t, v16i i) {
#if defined(__AVX512F__)
  return (v16f)_mm512_i32gather_ps((__m512i)i, t, 4);
#else
  v16f r;
  for( int k = 0; k<LANES; k++ ) r[k] = t[i[k]];
  return r;
#endif
}

// lookup tables as floats, with the derivative at each point (training only)
struct RnnTabs {
  // the grids of RnnInt: pre-activations at 1/PS, sigmoid at 1/ZS, tanh
  // and the state at 1/HS, y at 1/YS.  (Finer grids, 64/4096/2048/64,
  // measured no better on book1.)
  int PS = 32, ZS = 256, HS = 128, YS = 32, NT = 512;
  std::vector<float> sv, sd, tv, td;
  RnnTabs() {
    sv.resize(NT); sd.resize(NT); tv.resize(NT); td.resize(NT);
    for( int i = 0; i<NT; i++ ) {
      const double x = double(i-NT/2)/PS, s = 1/(1+exp(-x)), t = tanh(x);
      sv[i] = kSigT[i]/float(ZS); sd[i] = float(s*(1-s));
      tv[i] = kTanhT[i]/float(HS); td[i] = float(1-t*t);
    }
  }
};
static const RnnTabs& RTabs() { static RnnTabs t; return t; }

// activation: pre-activation a (real) -> table value and masked derivative
static INLINE void RAct(v16f a, const RnnTabs& tb, const float* tv, const float* td, v16f& val, v16f& der) {
  const float lo = -tb.NT/2, hi = tb.NT/2-1;
  const v16f P = vfloorf(a*float(tb.PS)+0.5f);
  const v16i in = (P>=lo)&(P<=hi);
  const v16f Pc = P<lo ? vset(lo) : (P>hi ? vset(hi) : P);
  const v16i idx = __builtin_convertvector(Pc, v16i)+tb.NT/2;
  val = vgather(tv, idx);
  der = (v16f)((v16i)vgather(td, idx)&in);
}

struct RnnGrp {
  AVec<v16f> hcur, XT, HT, ZT, RT, CT, RHT, DZT, DRT, DCT, YT, MYT, PRT;
  AVec<v16f> DAz, DAr, DAc, DYT, DLT, DXT, DYS;   // DYS: dy by step
  AVec<v16f> u1, u2, az, ar, ac, ay, lg, ex, yv, dhp, dz, dh, dac, daz, dar, du, du2, dhn;
  std::vector<int> in, tgt;
  std::vector<float> g, g2;        // g2: the squared per-lane gradients (Newton)
  AVec<v16f> GE;                   // the embedding's per-lane gradient (Newton)
  double loss = 0;
  void Init(const RnnCfg& c, int T, int np) {
    const int e = c.e, h = c.h, A = c.A;
    hcur.resize(h);
    XT.resize(e*T); HT.resize(h*(T+1)); ZT.resize(h*T); RT.resize(h*T); CT.resize(h*T);
    RHT.resize(h*T); DZT.resize(h*T); DRT.resize(h*T); DCT.resize(h*T); YT.resize(e*T);
    MYT.resize(e*T); PRT.resize(size_t(A)*T);
    DAz.resize(h*T); DAr.resize(h*T); DAc.resize(h*T); DYT.resize(e*T); DLT.resize(size_t(A)*T); DXT.resize(e*T); DYS.resize(e*T);
    u1.resize(e+h); u2.resize(e+h); az.resize(h); ar.resize(h); ac.resize(h); ay.resize(e);
    lg.resize(A); ex.resize(A); yv.resize(e); dhp.resize(h); dz.resize(h); dh.resize(h);
    dac.resize(h); daz.resize(h); dar.resize(h); du.resize(e+h); du2.resize(e+h); dhn.resize(h);
    in.assign(T*LANES, 0); tgt.assign(T*LANES, -1);
    g.assign(np, 0.0f);
  }
  void InitNewton(const RnnCfg& c, int np) { g2.assign(np, 0.0f); GE.resize(size_t(c.A+1)*c.e); }
};

// The gradient of one training window on a device (rnn_cl.inc).
struct RnnTrainer;
struct RnnTrainDev {
  virtual ~RnnTrainDev() {}
  virtual bool Grad(const RnnTrainer& tr, int w, bool first, float invN, float* g, double& loss) = 0;
};
// every byte's (lo, f, tot) under I, on the device; false: none, or it failed
static bool RnnDevCodes(const RnnInt& I, const byte* seq, uint n, uint csize, std::vector<uint>& res);

struct RnnTrainer {
  RnnCfg c;
  RnnOpt o;
  int off[RT_N+1], NP = 0;
  std::vector<float> th;           // NP weights, then RT_N log2 steps
  float st[RT_N];
  std::vector<int> ri;             // integer weights
  std::vector<float> q;            // their real values (s0: the state)
  // the quantized net in the layouts the kernels want
  std::vector<float> Wg[3], WgT[3], Oq, OqT, Eq, EqT, bg[3], ob, h0;
  // data
  std::vector<int> sym;            // lane-major: lane*L + t, the symbol at position t (or -1)
  int lanes = 0, groups = 0, csize = 0, L = 0, nT = 0;
  qword nsym = 0;
  const byte* dat = 0;
  byte idx[256] = {};
  std::vector<RnnGrp> G;
  std::vector<byte> seqidx;        // the segment as alphabet indices
  std::unique_ptr<RnnTrainDev> dev;   // -d: windows on the device
  long dev_steps = 0, host_steps = 0;
  double train_s = 0;
  Pool& pool;
  // The estimate shown while training.  calib codes the segment with the
  // current weights as the encoder will, and returns its size and its coded
  // data's, in bytes; false if it cannot.  It runs at 4 epochs, only when
  // the progress is shown, and does not change the training.
  std::function<bool(double& seg, double& data)> calib;
  double est_bytes = 0;            // the final estimate
  double cal_s = 0;                // time in calib
  double ModelBytes() const { RnnInt I; Export(I); Wr w; I.Write(w); return double(w.b.size()); }

  RnnTrainer(Pool& p) : pool(p) {}

  void Setup(const RnnCfg& cfg, const RnnOpt& opt, const byte* d, uint n, const byte* idx, uint cs) {
    c = cfg; o = opt;
    NP = 0;
    for( int k = 0; k<RT_N; k++ ) { off[k] = NP; NP += RnnSize(c, k); }
    off[RT_N] = NP;
    th.assign(NP+RT_N, 0.0f);
    Rng r(o.seed);
    auto fill = [&](int k, double sd) { for( int i = off[k]; i<off[k+1]; i++ ) th[i] = float(sd*r.normal()); };
    fill(RT_E, 0.5);
    for( int g = 0; g<3; g++ ) { fill(RT_ZX+g, 1/sqrt(c.e)); fill(RT_ZH+g, 1/sqrt(c.h)); }
    fill(RT_O, 1/sqrt(c.h));
    for( int i = off[RT_ZB]; i<off[RT_ZB+1]; i++ ) th[i] = -1.0f;
    for( int k = 0; k<RT_N; k++ ) th[NP+k] = float(log2(RtMatrix(k) ? 0.06 : 0.05));
    ri.assign(NP, 0); q.assign(NP, 0.0f);
    csize = cs;
    lanes = NChunks(n, cs);
    groups = (lanes+LANES-1)/LANES;
    L = (cs+o.T-1)/o.T*o.T;
    nT = L/o.T;
    nsym = n;
    dat = d;
    memcpy(this->idx, idx, 256);
    sym.assign(size_t(groups)*LANES*L, -1);
    for( int b = 0; b<lanes; b++ )
      for( uint t = 0; t<cs && size_t(b)*cs+t<n; t++ ) sym[size_t(b)*L+t] = idx[d[size_t(b)*cs+t]];
    seqidx.resize(n);
    for( uint i = 0; i<n; i++ ) seqidx[i] = idx[d[i]];
    G.resize(groups);
    for( auto& g : G ) { g.Init(c, o.T, NP); if( o.newton>0 ) g.InitNewton(c, NP); }
  }

  // The latent weights become integers, the real values and the kernels'
  // layouts in 6 groups, which run in parallel: a gate's three tensors (3
  // groups), the output layer, the embedding, and the output bias with the
  // initial state.
  enum { QG = 6 };
  static int GroupTensors(int grp, int* ks) {
    if( grp<3 ) { ks[0] = RT_ZX+grp; ks[1] = RT_ZH+grp; ks[2] = RT_ZB+grp; return 3; }
    if( grp==3 ) { ks[0] = RT_O; return 1; }
    if( grp==4 ) { ks[0] = RT_E; return 1; }
    ks[0] = RT_OB; ks[1] = RT_S0; return 2;
  }
  void QuantInts(int k) {
    if( k==RT_S0 ) {
      const int HS = RTabs().HS;
      for( int i = off[k]; i<off[k+1]; i++ ) {
        ri[i] = Clamp((long long)floor(HS*tanh(double(th[i]))+0.5), -HS, HS-1);
        q[i] = ri[i]/float(HS);
      }
      return;
    }
    st[k] = exp2f(th[NP+k]);
    const int lim = RtLim(k);
    for( int i = off[k]; i<off[k+1]; i++ ) {
      ri[i] = Clamp((long long)floorf(th[i]/st[k]+0.5f), -lim, lim);
      q[i] = ri[i]*st[k];
    }
  }
  void QuantGroup(int grp) {
    const int e = c.e, h = c.h, A = c.A, eh = e+h;
    int ks[3];
    for( int u = 0, nk = GroupTensors(grp, ks); u<nk; u++ ) QuantInts(ks[u]);
    if( grp<3 ) {
      const int g = grp;
      Wg[g].resize(size_t(h)*eh); WgT[g].resize(size_t(h)*eh); bg[g].resize(h);
      for( int i = 0; i<h; i++ ) {
        for( int j = 0; j<e; j++ ) Wg[g][i*eh+j] = q[off[RT_ZX+g]+i*e+j];
        for( int j = 0; j<h; j++ ) Wg[g][i*eh+e+j] = q[off[RT_ZH+g]+i*h+j];
        bg[g][i] = q[off[RT_ZB+g]+i];
      }
      for( int i = 0; i<h; i++ ) for( int j = 0; j<eh; j++ ) WgT[g][j*h+i] = Wg[g][i*eh+j];
    } else if( grp==3 ) {
      Oq.assign(q.begin()+off[RT_O], q.begin()+off[RT_O+1]);
      OqT.resize(size_t(h)*e);
      for( int i = 0; i<e; i++ ) for( int j = 0; j<h; j++ ) OqT[j*e+i] = Oq[i*h+j];
    } else if( grp==4 ) {
      Eq.assign(q.begin()+off[RT_E], q.begin()+off[RT_E+1]);
      EqT.resize(size_t(e)*A);
      for( int k = 0; k<A; k++ ) for( int i = 0; i<e; i++ ) EqT[i*A+k] = Eq[k*e+i];
    } else {
      ob.assign(q.begin()+off[RT_OB], q.begin()+off[RT_OB+1]);
      h0.assign(q.begin()+off[RT_S0], q.begin()+off[RT_S0+1]);
    }
  }
  void Quantize() { pool.Run(QG, [&](int g, int) { QuantGroup(g); }); }

  // forward and backward of one window of T steps for 16 lanes; gradients
  // with respect to the quantized values go to G[gi].g
  // One group's window, run by a team of nsub threads (this one is sub).
  // Each thread takes a share of the rows of every product and elementwise
  // loop, and the team meets at bar where a phase reads rows another thread
  // wrote: twice per step forward, twice backward, and 8 times more.  A
  // row's arithmetic does not depend on the share or the schedule, so the
  // gradients are the same for any team size.
  void Window(int gi, int w, bool first, float invN, int sub = 0, int nsub = 1, SpinBarrier* bar = 0) {
    RnnGrp& B = G[gi];
    const RnnTabs& tb = RTabs();
    const int e = c.e, h = c.h, A = c.A, eh = e+h, T = o.T, T1 = T+1;
    const float fZS = float(tb.ZS), fHS = float(tb.HS), fYS = float(tb.YS);
    auto share = [&](int n, int& a, int& b) { a = int(qword(n)*sub/nsub); b = int(qword(n)*(sub+1)/nsub); };
    auto sync = [&] { if( nsub>1 ) bar->Wait(); };
    int ea, eb, ha, hb, ka, kb, ta, tz;           // this thread's rows of e, h, A, and steps
    share(e, ea, eb); share(h, ha, hb); share(A, ka, kb); share(T, ta, tz);
    // rows [a,b) of a product
    auto mv = [&](const float* W, int cols, const v16f* in, const float* bias, v16f* out, int a, int b, bool acc) {
      if( b>a ) RMatVec(W+size_t(a)*cols, b-a, cols, in, bias ? bias+a : 0, out+a, acc);
    };
    for( int t = ta; t<tz; t++ )
      for( int l = 0; l<LANES; l++ ) {
        const size_t base = size_t(gi*LANES+l)*L;
        const int p = w*T+t;
        const int s = p==0 ? A : sym[base+p-1];
        B.in[t*LANES+l] = s<0 ? A : s;
        B.tgt[t*LANES+l] = sym[base+p];
      }
    if( first ) for( int j = ha; j<hb; j++ ) B.hcur[j] = vset(h0[j]);
    sync();
    // u1 = [x; h] of step t: the embedded symbol, and the state
    auto inputs = [&](int t) {
      for( int j = ea; j<eb; j++ ) {
        v16f x;
        for( int l = 0; l<LANES; l++ ) x[l] = Eq[size_t(B.in[t*LANES+l])*e+j];
        B.u1[j] = B.XT[j*T+t] = x;
      }
      for( int j = ha; j<hb; j++ ) { B.u1[e+j] = B.hcur[j]; B.HT[j*T1+t] = B.hcur[j]; }
    };
    inputs(0);
    sync();
    // forward: the two phases of step t's state, each followed by a sync.
    // The output layer does not feed back, and runs behind: y and the
    // logits of step t-1, the softmax of step t-2.
    for( int t = 0; t<T+2; t++ ) {
      const int ty = t-1, ts = t-2;
      if( t<T ) {                                // the gates, and r*h
        for( int j = ea; j<eb; j++ ) B.u2[j] = B.u1[j];
        mv(Wg[0].data(), eh, B.u1.data(), bg[0].data(), B.az.data(), ha, hb, false);
        mv(Wg[1].data(), eh, B.u1.data(), bg[1].data(), B.ar.data(), ha, hb, false);
        for( int i = ha; i<hb; i++ ) {
          v16f v, d;
          RAct(B.az[i], tb, tb.sv.data(), tb.sd.data(), v, d); B.ZT[i*T+t] = v; B.DZT[i*T+t] = d;
          RAct(B.ar[i], tb, tb.sv.data(), tb.sd.data(), v, d); B.RT[i*T+t] = v; B.DRT[i*T+t] = d;
          const v16f rh = vfloorf((v*fZS)*(B.hcur[i]*fHS)*(1.0f/fZS)+0.5f)*(1.0f/fHS);
          B.u2[e+i] = rh; B.RHT[i*T+t] = rh;
        }
      }
      if( ty>=0 && ty<T ) {                      // y of the state hcur, until the next phase
        mv(Oq.data(), h, B.hcur.data(), 0, B.ay.data(), ea, eb, false);
        for( int i = ea; i<eb; i++ ) {
          const v16f P = vfloorf(B.ay[i]*fYS+0.5f);
          const v16i in = (P>=-8*fYS)&(P<=8*fYS-1);
          const v16f Pc = P<-8*fYS ? vset(-8*fYS) : (P>8*fYS-1 ? vset(8*fYS-1) : P);
          B.yv[i] = B.YT[i*T+ty] = Pc*(1.0f/fYS);
          B.MYT[i*T+ty] = (v16f)(in&(v16i)vset(1.0f));
        }
      }
      if( ts>=0 ) {                              // every thread finds the maximum itself
        v16f mx = B.lg[0];
        for( int k = 1; k<A; k++ ) mx = B.lg[k]>mx ? B.lg[k] : mx;
        for( int k = ka; k<kb; k++ ) B.ex[k] = vexp2((B.lg[k]-mx)*1.44269504f);
      }
      sync();
      if( t<T ) {                                // the candidate, and the new state
        mv(Wg[2].data(), eh, B.u2.data(), bg[2].data(), B.ac.data(), ha, hb, false);
        for( int i = ha; i<hb; i++ ) {
          v16f v, d;
          RAct(B.ac[i], tb, tb.tv.data(), tb.td.data(), v, d); B.CT[i*T+t] = v; B.DCT[i*T+t] = d;
          const v16f zi = B.ZT[i*T+t]*fZS, hi = B.hcur[i]*fHS;
          const v16f hn = vfloorf(((fZS-zi)*hi+zi*(v*fHS)+0.5f*fZS)*(1.0f/fZS))*(1.0f/fHS);
          B.hcur[i] = hn; B.HT[i*T1+t+1] = hn;
        }
        if( t+1<T ) inputs(t+1);
      }
      if( ty>=0 && ty<T ) mv(Eq.data(), e, B.yv.data(), ob.data(), B.lg.data(), ka, kb, false);
      if( ts>=0 ) {                              // every thread sums in order
        v16f sum = vset(0.0f);
        for( int k = 0; k<A; k++ ) sum += B.ex[k];
        const v16f is = 1.0f/sum;
        for( int k = ka; k<kb; k++ ) B.PRT[size_t(k)*T+ts] = B.ex[k]*is;
        if( sub==0 )
          for( int l = 0; l<LANES; l++ ) {
            const int y = B.tgt[ts*LANES+l];
            if( y>=0 ) B.loss -= log2(std::max(1e-30f, B.ex[y][l]*is[l]));
          }
      }
      sync();
    }
    // backward through time (the gradient stops at the window start).  The
    // output layer's gradients do not depend on the state's: every step's
    // first.  dl is small, and every thread computes all of it.
    const float sc = invN/0.69314718f;
    v16f dl[256];                                // A <= 256
    for( int t = 0; t<T; t++ ) {
      v16f wt;
      for( int l = 0; l<LANES; l++ ) wt[l] = B.tgt[t*LANES+l]>=0 ? sc : 0.0f;
      for( int k = 0; k<A; k++ ) dl[k] = B.PRT[size_t(k)*T+t]*wt;
      for( int l = 0; l<LANES; l++ ) {
        const int y = B.tgt[t*LANES+l];
        if( y>=0 ) dl[y][l] -= sc;
      }
      for( int k = ka; k<kb; k++ ) B.DLT[size_t(k)*T+t] = dl[k];
      v16f* dy = B.DYS.data()+size_t(t)*e;
      mv(EqT.data(), A, dl, 0, dy, ea, eb, false);
      for( int i = ea; i<eb; i++ ) { dy[i] *= B.MYT[i*T+t]; B.DYT[i*T+t] = dy[i]; }
    }
    sync();                                      // dy whole
    // A product over x and h rows (eh) is split as [ea,eb) and e+[ha,hb), so
    // that the thread owning state row j also owns product row e+j.
    auto mveh = [&](const float* W, const v16f* in, v16f* out, bool acc) {
      mv(W, h, in, 0, out, ea, eb, acc);
      mv(W, h, in, 0, out, e+ha, e+hb, acc);
    };
    for( int j = ha; j<hb; j++ ) B.dhn[j] = vset(0.0f);
    for( int t = T-1; t>=0; t-- ) {
      mv(OqT.data(), e, B.DYS.data()+size_t(t)*e, 0, B.dhp.data(), ha, hb, false);
      for( int i = ha; i<hb; i++ ) {
        const v16f dhp = B.dhp[i]+B.dhn[i], Z = B.ZT[i*T+t], H = B.HT[i*T1+t];
        B.dz[i] = dhp*(B.CT[i*T+t]-H);
        B.dh[i] = dhp*(1.0f-Z);
        B.dac[i] = B.DAc[i*T+t] = dhp*Z*B.DCT[i*T+t];
      }
      sync();                                    // dac whole
      mveh(WgT[2].data(), B.dac.data(), B.du.data(), false);
      for( int j = ha; j<hb; j++ ) {
        const v16f drh = B.du[e+j];
        B.dh[j] += drh*B.RT[j*T+t];
        B.dar[j] = B.DAr[j*T+t] = drh*B.HT[j*T1+t]*B.DRT[j*T+t];
        B.daz[j] = B.DAz[j*T+t] = B.dz[j]*B.DZT[j*T+t];
      }
      sync();                                    // daz, dar whole
      mveh(WgT[0].data(), B.daz.data(), B.du2.data(), false);
      mveh(WgT[1].data(), B.dar.data(), B.du2.data(), true);
      for( int j = ea; j<eb; j++ ) B.DXT[j*T+t] = B.du[j]+B.du2[j];
      for( int j = ha; j<hb; j++ ) B.dhn[j] = B.dh[j]+B.du2[e+j];
    }
    sync();                                      // every step's gradients whole
    // the weight gradients, each thread its rows of every tensor
    float* g = B.g.data();
    float* g2 = o.newton>0 ? B.g2.data() : 0;   // and the squares of the lanes' sums
    auto o2 = [&](int k, size_t i) { return g2 ? g2+off[k]+i : (float*)0; };
    if( first ) for( int j = ha; j<hb; j++ ) {
      g[off[RT_S0]+j] += hsum(B.dhn[j]);
      if( g2 ) g2[off[RT_S0]+j] += hsum(B.dhn[j]*B.dhn[j]);
    }
    for( int gt = 0; gt<3; gt++ ) {
      const v16f* DA = gt==0 ? B.DAz.data() : (gt==1 ? B.DAr.data() : B.DAc.data());
      if( hb>ha ) {
        ROuterAcc(g+off[RT_ZX+gt]+size_t(ha)*e, hb-ha, e, DA+size_t(ha)*T, T, B.XT.data(), T, T, o2(RT_ZX+gt, size_t(ha)*e));
        ROuterAcc(g+off[RT_ZH+gt]+size_t(ha)*h, hb-ha, h, DA+size_t(ha)*T, T, gt<2 ? B.HT.data() : B.RHT.data(), gt<2 ? T1 : T, T,
                  o2(RT_ZH+gt, size_t(ha)*h));
      }
      for( int i = ha; i<hb; i++ ) {
        v16f s = vset(0.0f);
        for( int t = 0; t<T; t++ ) s += DA[i*T+t];
        g[off[RT_ZB+gt]+i] += hsum(s);
        if( g2 ) g2[off[RT_ZB+gt]+i] += hsum(s*s);
      }
    }
    if( eb>ea ) ROuterAcc(g+off[RT_O]+size_t(ea)*h, eb-ea, h, B.DYT.data()+size_t(ea)*T, T, B.HT.data()+1, T1, T, o2(RT_O, size_t(ea)*h));
    if( kb>ka ) ROuterAcc(g+off[RT_E]+size_t(ka)*e, kb-ka, e, B.DLT.data()+size_t(ka)*T, T, B.YT.data(), T, T);
    for( int k = ka; k<kb; k++ ) {
      v16f s = vset(0.0f);
      for( int t = 0; t<T; t++ ) s += B.DLT[size_t(k)*T+t];
      g[off[RT_OB]+k] += hsum(s);
      if( g2 ) g2[off[RT_OB]+k] += hsum(s*s);
    }
    // the embedding: row s (A, the start, goes with the last share)
    const int sa = ka, sz = sub==nsub-1 ? A+1 : kb;
    for( int t = 0; t<T; t++ )
      for( int l = 0; l<LANES; l++ ) {
        const int s = B.in[t*LANES+l];
        if( s<sa || s>=sz ) continue;
        float* ge = g+off[RT_E]+size_t(s)*e;
        for( int j = 0; j<e; j++ ) ge[j] += B.DXT[j*T+t][l];
      }
    if( g2 ) {
      // the embedding's rows serve the input and the output: its lanes'
      // sums take both before they are squared
      v16f* GE = B.GE.data();
      for( size_t i = size_t(sa)*e; i<size_t(sz)*e; i++ ) GE[i] = vset(0.0f);
      if( kb>ka ) ROuterAcc(0, kb-ka, e, B.DLT.data()+size_t(ka)*T, T, B.YT.data(), T, T, 0, GE+size_t(ka)*e);
      for( int t = 0; t<T; t++ )
        for( int l = 0; l<LANES; l++ ) {
          const int s = B.in[t*LANES+l];
          if( s<sa || s>=sz ) continue;
          for( int j = 0; j<e; j++ ) GE[size_t(s)*e+j][l] += B.DXT[j*T+t][l];
        }
      for( size_t i = size_t(sa)*e; i<size_t(sz)*e; i++ ) g2[off[RT_E]+i] += hsum(GE[i]*GE[i]);
    }
  }

  // two-sided geometric code length of a matrix's integers, bits; c = -log2(theta)
  static double GeoBits(const int* r, int n, double* cbit) {
    double s = 0;
    for( int i = 0; i<n; i++ ) s += abs(r[i]);
    const double m = s/n+1e-6, theta = (sqrt(1+m*m)-1)/m;
    if( cbit ) *cbit = -log2(theta);
    return -n*log2((1-theta)/(1+theta))-s*log2(theta);
  }
  double ModelBits() const {
    double b = 0;
    for( int k = 0; k<RT_N; k++ ) {
      const int n = off[k+1]-off[k];
      if( k!=RT_S0 ) b += GeoBits(&ri[off[k]], n, 0);
      else b += 8.0*n;
    }
    return b+16*RT_N+8*12*4;
  }

  // Returns the estimated total size in bits (data + model).
  double Train(const char* tag) {
    std::vector<float> m(th.size(), 0.0f), v(th.size(), 0.0f), gr(th.size()), avg;
    const bool nt = o.newton>0;
    std::vector<float> gr2(nt ? NP : 0);
    if( nt ) for( int i = 0; i<NP; i++ ) v[i] = o.r0;
    if( nt ) dev.reset();                         // the device gives no per-lane squares
    std::vector<float> wc(nT);
    for( int w = 0; w<nT; w++ ) {   // valid positions per window
      qword cnt = 0;
      for( int b = 0; b<groups*LANES; b++ )
        for( int t = 0; t<o.T; t++ ) cnt += sym[size_t(b)*L+w*o.T+t]>=0;
      wc[w] = cnt ? 1.0f/cnt : 0.0f;
    }
    const long tot = long(o.epochs)*nT;
    // the threads beyond one per group join the groups' windows as teams;
    // a team spins at its barriers, so no more threads than the machine's
    const int hw = int(std::thread::hardware_concurrency());
    const int team = std::max(1, (hw>0 ? std::min(pool.n_threads, hw) : pool.n_threads)/std::max(1, groups));
    std::vector<std::unique_ptr<SpinBarrier>> bars;
    for( int i = 0; i<groups; i++ ) bars.emplace_back(new SpinBarrier(team));
    long step = 0;
    const double t0 = wall();
    double last = 1e30;
    double tp = t0;
    // the calibrations: at 5%, 30%, 70% and 97% of the epochs.  Each keeps
    // its coded data per training-loss bit (k) and its header bytes; the
    // last also its coded data per ideal bit of the network alone (kx), and
    // the same for the averaged weights (kxa), which the end may keep.
    int cps[4], ncp = 0;
    for( double f : {0.05, 0.3, 0.7, 0.97} ) {
      const int e = std::max(1, int(ceil(f*o.epochs)))-1;
      if( !ncp || e>cps[ncp-1] ) cps[ncp++] = e;
    }
    double k = 0, kx = 0, kxa = 0, hdr = 0, est = 0;
    cal_s = 0;
    Quantize();                                   // then after every update
    for( int ep = 0; ep<o.epochs; ep++ ) {
      for( auto& g : G ) g.loss = 0;
      double dloss = 0;
      for( int w = 0; w<nT; w++ ) {
        step++;
        // gradients: on the device, or summed over the host's lane groups
        // in order; then from the quantized values back to the latent
        // weights and the log2 steps
        std::fill(gr.begin(), gr.end(), 0.0f);
        if( dev && !dev->Grad(*this, w, w==0, wc[w], gr.data(), dloss) ) {
          dev.reset();
          std::fill(gr.begin(), gr.end(), 0.0f);
          // the host's lanes restart from the learned state
          for( auto& g : G ) for( int j = 0; j<c.h; j++ ) g.hcur[j] = vset(h0[j]);
        }
        if( dev ) dev_steps++;
        else {
          host_steps++;
          for( auto& g : G ) { std::fill(g.g.begin(), g.g.end(), 0.0f); std::fill(g.g2.begin(), g.g2.end(), 0.0f); }
          pool.Run(groups*team, [&](int j, int) { Window(j/team, w, w==0, wc[w], j%team, team, bars[j/team].get()); });
        }
        const bool hostg = !dev;
        pool.Run(RT_N, [&](int k, int) {           // per tensor
          const double ln2 = 0.6931471805599453;
          if( hostg ) for( auto& g : G ) for( int i = off[k]; i<off[k+1]; i++ ) gr[i] += g.g[i];
          if( nt ) {
            // the per-target Fisher information: N times the squared lane sums
            for( int i = off[k]; i<off[k+1]; i++ ) gr2[i] = 0;
            for( auto& g : G ) for( int i = off[k]; i<off[k+1]; i++ ) gr2[i] += g.g2[i];
            for( int i = off[k]; i<off[k+1]; i++ ) gr2[i] /= wc[w];
          }
          if( k==RT_S0 ) {
            for( int i = off[k]; i<off[k+1]; i++ ) {
              const float tt = tanhf(th[i]);
              gr[i] *= 1-tt*tt;
              if( nt ) gr2[i] *= (1-tt*tt)*(1-tt*tt);
            }
            return;
          }
          const float s = st[k];
          const int lim = RtLim(k);
          double cb = 0, gls = 0;
          GeoBits(&ri[off[k]], off[k+1]-off[k], &cb);   // every tensor pays for its bits
          cb *= o.lam/nsym;
          for( int i = off[k]; i<off[k+1]; i++ ) {
            const float u = th[i]/s;
            const bool clip = fabsf(floorf(u+0.5f))>lim;
            const float gq = gr[i];
            if( clip ) { gr[i] = 0; gls += gq*ri[i]*s*ln2; continue; }
            gls += gq*(ri[i]-u)*s*ln2;
            if( cb>0 && ri[i] ) {
              const float sg = ri[i]>0 ? 1.0f : -1.0f;
              gr[i] += float(cb*sg/s);
              gls += cb*sg*(-u*ln2);
            }
          }
          gr[NP+k] = float(gls);
        });
        double nn = 0;
        for( float x : gr ) nn += double(x)*x;
        nn = sqrt(nn);
        const float clipf = nn>1.0 ? float(1.0/nn) : 1.0f;
        const double fr = double(step)/tot;
        const float lr = float(o.lr*std::min(1.0, step/200.0)*(0.5*(1+cos(3.141592653589793*std::min(1.0, fr)))+0.01));
        const float c1 = 1-powf(0.9f, (float)step), c2 = 1-powf(0.99f, (float)step);
        // per layout group: Adam, the average, and the next window's weights
        const bool ema = o.ema>0 && fr>=0.8, ema0 = ema && avg.empty();
        if( ema0 ) avg.resize(th.size());
        const float sch = lr/o.lr;                 // the schedule, 0..1
        pool.Run(QG, [&](int grp, int) {
          auto upd = [&](size_t i, float wdk) {
            const float g = gr[i]*clipf;
            if( wdk>0 ) th[i] -= lr*wdk*th[i];
            if( nt && i<size_t(NP) ) {
              // ParamUpdater: Accum, StepRaw, Apply
              m[i] = std::max(-o.dclip, std::min(o.dclip, o.mD*m[i]+g));
              v[i] = std::max(0.0f, std::min(o.rclip, o.mR*v[i]+gr2[i]));
              th[i] -= sch*std::max(-o.smax, std::min(o.smax, o.nw*m[i]/(v[i]+o.inc)));
            } else {
              m[i] = 0.9f*m[i]+0.1f*g;
              v[i] = 0.99f*v[i]+0.01f*g*g;
              th[i] -= lr*(m[i]/c1)/(sqrtf(v[i]/c2)+1e-8f);
            }
            if( ema ) avg[i] = ema0 ? th[i] : o.ema*avg[i]+(1-o.ema)*th[i];
          };
          int ks[3];
          for( int u = 0, nk = GroupTensors(grp, ks); u<nk; u++ ) {
            const float wdk = o.Wd(ks[u]);
            for( int i = off[ks[u]]; i<off[ks[u]+1]; i++ ) upd(size_t(i), wdk);
            upd(size_t(NP+ks[u]), 0.0f);
          }
          QuantGroup(grp);
        });
      }
      double loss = dloss;
      for( auto& g : G ) loss += g.loss;
      if( !std::isfinite(loss) ) return 1e30;
      last = loss+ModelBits();
      if( o.verbose ) {
        // the exact model, and the last calibration's header and data,
        // the data scaled by the training loss
        const double mb = ModelBytes();
        if( calib && std::find(cps, cps+ncp, ep)!=cps+ncp ) {
          const double q = wall();
          double seg, data;
          if( calib(seg, data) ) {
            k = data*8/loss;
            hdr = seg-data-mb;
            if( ep==cps[ncp-1] ) {
              kx = data*8/(Exact()-8*mb);
              if( !avg.empty() ) {
                std::vector<float> keep = th;
                th = avg;
                Quantize();
                const double mba = ModelBytes();
                double sa, da;
                if( calib(sa, da) ) kxa = da*8/(Exact()-8*mba);
                th.swap(keep);
                Quantize();                      // the latents as they were
              }
            }
            if( o.verbose>1 )
              fprintf(stderr, "  %s ep %4d/%d  coded: %.0f B, of it data %.0f B (%.4f of the training loss), %.1fs\n",
                      tag, ep+1, o.epochs, seg, data, k, wall()-q);
          }
          cal_s += wall()-q;
        }
        est = mb+hdr+(k>0 ? k : 1)*loss/8;
        if( o.verbose>1 && (ep%10==9 || ep==o.epochs-1 || ep==0) )
          fprintf(stderr, "  %s ep %4d/%d  data %.0f B (%.4f bpc)  model %.0f B  estimate %.0f B  %.0fs\n",
                  tag, ep+1, o.epochs, loss/8, loss/nsym, mb, est, wall()-t0);
        else if( o.verbose==1 && (wall()-tp>=1 || ep==o.epochs-1) ) {
          tp = wall();
          fprintf(stderr, "\r  training: epoch %d/%d, %.0f B estimated, %.0fs ", ep+1, o.epochs, est, tp-t0);
        }
      }
    }
    train_s = wall()-t0-cal_s;
    double fin = 0;                               // the chosen weights' exact size, if known
    bool ua = false;                              // the average is kept
    if( !avg.empty() ) {
      // keep the averaged latents if the exact size says so
      const double a = Exact();
      std::vector<float> keep = th;
      th = avg;
      Quantize();
      const double b = Exact();
      if( o.verbose>1 ) fprintf(stderr, "  exact size: last %.0f B, averaged %.0f B\n", a/8, b/8);
      if( b<a ) { last = b; ua = true; } else { th = keep; Quantize(); last = a; }
      fin = last;
    }
    est_bytes = est;
    if( o.verbose && kx>0 ) {
      // the chosen weights: their exact model, the ideal bits of the
      // network alone scaled by the last calibration
      const double mb = ModelBytes();
      if( !fin ) fin = Exact();
      est_bytes = mb+hdr+(ua && kxa>0 ? kxa : kx)*(fin-8*mb)/8;
    }
    if( o.verbose==1 )
      fprintf(stderr, "\r  training: epoch %d/%d, %.0f B estimated, %.0fs \n", o.epochs, o.epochs, est_bytes, wall()-t0);
    return last;
  }

  // exact size in bits of the integer net: coded model + ideal data bits
  double Exact() {
    RnnInt I;
    Export(I);
    Wr w;
    I.Write(w);
    std::vector<double> lb(lanes, 0.0);
    std::vector<uint> res;
    if( RnnDevCodes(I, seqidx.data(), uint(nsym), csize, res) ) {
      for( int b = 0; b<lanes; b++ ) {
        const size_t e = std::min<size_t>(nsym, size_t(b+1)*csize);
        for( size_t i = size_t(b)*csize; i<e; i++ ) lb[b] += log2(double(res[i*3+2])/res[i*3+1]);
      }
    } else pool.Run(lanes, [&](int b, int) {
      int hs[RNN_MAXH], lg[256];
      uint f[256];
      I.Start(hs);
      int s = c.A;
      const uint e = std::min<uint>(uint(nsym), uint(b+1)*csize);
      for( uint i = uint(b)*csize; i<e; i++ ) {
        I.Step(hs, s, lg);
        const uint tot = RnnFreqs(lg, c.A, f);
        s = idx[dat[i]];
        lb[b] += log2(double(tot)/f[s]);
      }
    });
    double bits = 8.0*w.b.size();
    for( double x : lb ) bits += x;
    return bits;
  }

  void Export(RnnInt& I) const {
    I.c = c;
    for( int k = 0; k<RT_N; k++ ) I.t[k].assign(ri.begin()+off[k], ri.begin()+off[k+1]);
    const double F = double(1<<RNN_F), u = 16/0.6931471805599453;
    for( int g = 0; g<3; g++ ) {
      I.Mx[g] = llround(32.0*st[RT_ZX+g]*st[RT_E]*F);
      I.Mh[g] = llround(32.0*st[RT_ZH+g]/128*F);
      I.Mb[g] = llround(32.0*st[RT_ZB+g]*F);
    }
    I.My = llround(32.0*st[RT_O]/128*F);
    I.Ml = llround(u*st[RT_E]/32*F);
    I.Mob = llround(u*st[RT_OB]*F);
    I.Prep();
  }
};
