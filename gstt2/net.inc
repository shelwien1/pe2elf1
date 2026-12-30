// net.inc - the network stored with a segment: a GRU over the bytes that
// corrects the bank's bit predictions (residual: the bank is computed first
// and never sees the network).
//
//   x  = E[previous symbol]
//   z  = sig(Wzx x + Wzh h + bz),  r = sig(Wrx x + Wrh h + br)
//   c  = tanh(Wcx x + Wch (r*h) + bc),  h' = h + z*(c-h)
//   y  = O h'                       (the byte's code, e values)
//   g  = G.h' + gb                  (how much to trust the bank)
//   bit logit = st*(1+g) + V[node].y + vb[node]
// st: the bank's stretched probability of the bit.  Every value is an
// integer on a fixed grid: pre-activations 1/32 in [-8,8), sigmoid 1/256,
// tanh and the state 1/128, y 1/32, g and logits 1/256 nat.  Weights are
// integers (|q| <= 2047) times a per-tensor step, which the decoder applies
// as a fixed-point multiplier (2^-24), so inference is integer only and
// identical on every compiler and device.

static const int kSigT[512] = {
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
static const int kTanhT[512] = {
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

enum { NT_E, NT_ZX, NT_RX, NT_CX, NT_ZH, NT_RH, NT_CH, NT_O, NT_V, NT_G,     // matrices
       NT_ZB, NT_RB, NT_CB, NT_VB, NT_GB, NT_N };                           // vectors
constexpr int NET_F = 24, NET_QLIM = 2047, NET_MAXH = 256, NET_MAXE = 64;
// |M| <= 2^32 and every product sum below 2^28: the three terms of a
// pre-activation stay below 2^62
static const long long NET_MLIM = 1ll<<32;

struct NetShape {
  int A = 0, e = 32, h = 64, nn = 0;     // alphabet, embedding, state, coded tree nodes
  void Dims(int k, int& r, int& c) const {
    switch( k ) {
      case NT_E: r = A+1; c = e; break;
      case NT_ZX: case NT_RX: case NT_CX: r = h; c = e; break;
      case NT_ZH: case NT_RH: case NT_CH: r = h; c = h; break;
      case NT_O: r = e; c = h; break;
      case NT_V: r = nn; c = e; break;
      case NT_G: r = 1; c = h; break;
      case NT_VB: r = nn; c = 1; break;
      case NT_GB: r = 1; c = 1; break;
      default: r = h; c = 1; break;
    }
  }
  int Size(int k) const { int r, c; Dims(k, r, c); return r*c; }
};

// The tree nodes over an alphabet: node c0 (1..255, the byte's bits so far
// with a leading 1) is coded when both of its subtrees hold a symbol of the
// alphabet.  id[c0]: its row in V, or -1; force[c0]: the bit when it is not
// coded (or -1 if no symbol lies below it at all).  sym: a byte's index in
// the alphabet of A symbols.
struct Tree {
  short id[256];
  signed char force[256];
  byte sym[256];
  int nn = 0, A = 0;
  void Build(const byte* mask) {
    uint s[512];
    A = 0;
    for( int i = 0; i<256; i++ ) { sym[i] = byte(A); if( mask[i] ) A++; }
    for( int i = 0; i<256; i++ ) s[256+i] = mask[i] ? 1 : 0;
    for( int k = 255; k>=1; k-- ) s[k] = s[2*k]+s[2*k+1];
    nn = 0;
    id[0] = -1; force[0] = -1;
    for( int k = 1; k<256; k++ ) {
      id[k] = -1;
      force[k] = -1;
      if( s[2*k] && s[2*k+1] ) id[k] = short(nn++);
      else if( s[2*k+1] ) force[k] = 1;
      else if( s[2*k] ) force[k] = 0;
    }
  }
};

static INLINE long long Shr(long long v, int s) { return v>=0 ? v>>s : ~((~v)>>s); }   // floor(v/2^s)
static INLINE int ClampI(long long v, int lo, int hi) { return v<lo ? lo : v>hi ? hi : int(v); }

// int16 dot product, n a multiple of 16, summed exactly in int32
static INLINE int Dot16(const int16_t* a, const int16_t* b, int n) {
#if defined(__AVX512BW__)
  __m512i s = _mm512_setzero_si512();
  int j = 0;
  for( ; j+32<=n; j += 32 ) s = _mm512_add_epi32(s, _mm512_madd_epi16(_mm512_loadu_si512(a+j), _mm512_loadu_si512(b+j)));
  int r = _mm512_reduce_add_epi32(s);
  for( ; j<n; j += 16 ) {
    const __m256i p = _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(a+j)), _mm256_loadu_si256((const __m256i*)(b+j)));
    __m128i q = _mm_add_epi32(_mm256_castsi256_si128(p), _mm256_extracti128_si256(p, 1));
    q = _mm_add_epi32(q, _mm_shuffle_epi32(q, 0x4E));
    r += _mm_cvtsi128_si32(_mm_add_epi32(q, _mm_shuffle_epi32(q, 0xB1)));
  }
  return r;
#elif defined(__AVX2__)
  __m256i s = _mm256_setzero_si256();
  for( int j = 0; j<n; j += 16 ) s = _mm256_add_epi32(s, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(a+j)), _mm256_loadu_si256((const __m256i*)(b+j))));
  __m128i q = _mm_add_epi32(_mm256_castsi256_si128(s), _mm256_extracti128_si256(s, 1));
  q = _mm_add_epi32(q, _mm_shuffle_epi32(q, 0x4E));
  return _mm_cvtsi128_si32(_mm_add_epi32(q, _mm_shuffle_epi32(q, 0xB1)));
#else
  int r = 0;
  for( int j = 0; j<n; j++ ) r += a[j]*b[j];
  return r;
#endif
}

// A matrix for MatVecN: per block of 16 rows, per pair of columns, the 16
// rows' two weights side by side
static void Interleave16(const std::vector<int16_t>& W, int R, int C, std::vector<int16_t>& o) {
  o.resize(size_t(R)*C);
  size_t p = 0;
  for( int rb = 0; rb<R; rb += 16 )
    for( int j = 0; j<C; j += 2 )
      for( int r = 0; r<16; r++ ) { o[p++] = W[size_t(rb+r)*C+j]; o[p++] = W[size_t(rb+r)*C+j+1]; }
}
// out[l][r] = sum_j W[r][j]*v[l][j] for NB lanes, R and C multiples of 16,
// exact in int32: 16 rows per multiply-add, the column pair broadcast; each
// weight load serves every lane
template <int NB> static INLINE void MatVecN(const int16_t* Wi, int R, int C, const int16_t* const* v, int* const* out) {
  for( int rb = 0; rb<R; rb += 16 ) {
    const int16_t* w = Wi+size_t(rb)*C;
#if defined(__AVX512BW__)
    __m512i a[NB];
    for( int l = 0; l<NB; l++ ) a[l] = _mm512_setzero_si512();
    for( int j = 0; j<C; j += 2 ) {
      const __m512i wv = _mm512_loadu_si512(w+size_t(j)*16);
      for( int l = 0; l<NB; l++ ) {
        int32_t p;
        memcpy(&p, v[l]+j, 4);
#if defined(__AVX512VNNI__)
        a[l] = _mm512_dpwssd_epi32(a[l], wv, _mm512_set1_epi32(p));
#else
        a[l] = _mm512_add_epi32(a[l], _mm512_madd_epi16(wv, _mm512_set1_epi32(p)));
#endif
      }
    }
    for( int l = 0; l<NB; l++ ) _mm512_storeu_si512(out[l]+rb, a[l]);
#elif defined(__AVX2__)
    for( int l = 0; l<NB; l++ ) {
      __m256i a0 = _mm256_setzero_si256(), a1 = _mm256_setzero_si256();
      for( int j = 0; j<C; j += 2 ) {
        int32_t p;
        memcpy(&p, v[l]+j, 4);
        const __m256i b = _mm256_set1_epi32(p);
        a0 = _mm256_add_epi32(a0, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(w+size_t(j)*16)), b));
        a1 = _mm256_add_epi32(a1, _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(w+size_t(j)*16+16)), b));
      }
      _mm256_storeu_si256((__m256i*)(out[l]+rb), a0);
      _mm256_storeu_si256((__m256i*)(out[l]+rb+8), a1);
    }
#else
    for( int l = 0; l<NB; l++ ) {
      int* o = out[l]+rb;
      for( int r = 0; r<16; r++ ) o[r] = 0;
      for( int j = 0; j<C; j += 2 )
        for( int r = 0; r<16; r++ ) o[r] += w[size_t(j)*16+2*r]*v[l][j]+w[size_t(j)*16+2*r+1]*v[l][j+1];
    }
#endif
  }
}

// ---------------------------------------------------------------------------
// The integer network (decoder and encoder)
// ---------------------------------------------------------------------------
struct NetLane {                 // one lane's state between bytes
  ALIGN(64) int16_t h[NET_MAXH];
  ALIGN(64) int16_t y[NET_MAXE];
  int g;
};

struct NetInt {
  NetShape c;
  std::vector<int> q[NT_N];
  long long M[NT_N] = {};        // fixed-point multipliers, by the matrix (or vector) they scale
  std::vector<int16_t> w16[NT_N], wi[NT_N];   // row-major; interleaved for MatVecN

  void Prep() {
    for( int k = 0; k<NT_N; k++ ) {
      w16[k].resize(q[k].size());
      for( size_t i = 0; i<q[k].size(); i++ ) w16[k][i] = int16_t(q[k][i]);
      int r, cc;
      c.Dims(k, r, cc);
      if( (k>=NT_ZX && k<=NT_CH) || k==NT_O ) Interleave16(w16[k], r, cc, wi[k]);
    }
  }

  void Start(NetLane& s) const {
    NetLane* p = &s;
    memset(s.h, 0, sizeof(s.h));
    Out<1>(&p);
  }
  // y and g from the states
  template <int NB> INLINE void Out(NetLane* const* s) const {
    const int h = c.h, e = c.e;
    const long long half = 1ll<<(NET_F-1);
    ALIGN(64) int a[NB][NET_MAXE];
    const int16_t* hv[NB];
    int* ap[NB];
    for( int l = 0; l<NB; l++ ) { hv[l] = s[l]->h; ap[l] = a[l]; }
    MatVecN<NB>(wi[NT_O].data(), e, h, hv, ap);
    for( int l = 0; l<NB; l++ ) {
      for( int k = 0; k<e; k++ ) s[l]->y[k] = int16_t(ClampI(Shr(M[NT_O]*a[l][k]+half, NET_F), -256, 255));
      s[l]->g = ClampI(Shr(M[NT_G]*Dot16(w16[NT_G].data(), s[l]->h, h)+M[NT_GB]*q[NT_GB][0]+half, NET_F), -255, 1023);
    }
  }
  // the states after symbol sym[l] in lane s[l], for nb lanes
  void StepN(NetLane* const* s, const int* sym, int nb) const {
#if defined(__AVX2__) && !(defined(__AVX512F__) && defined(__AVX512DQ__) && defined(__AVX512VL__))
    bool narrow = true;                          // the multipliers fit 32 bits
    for( int k = NT_ZX; k<=NT_CB; k++ ) narrow = narrow && M[k]==int(M[k]);
    if( narrow ) for( ; nb>0; ) {
      const int k = nb>=8 ? 8 : nb>=4 ? 4 : 1;
      if( k==8 ) StepV<8>(s, sym); else if( k==4 ) StepV<4>(s, sym); else StepV<1>(s, sym);
      s += k; sym += k; nb -= k;
    }
#endif
    for( int l0 = 0; l0<nb; l0 += 8 ) {
      const int k = std::min(8, nb-l0);
      switch( k ) {
        case 8: StepB<8>(s+l0, sym+l0); break;
        case 4: StepB<4>(s+l0, sym+l0); break;
        default: for( int l = 0; l<k; l++ ) StepB<1>(s+l0+l, sym+l0+l); break;
      }
    }
  }
#if defined(__AVX2__)
  // StepB by AVX2, which has neither its 64-bit products nor its shift: the
  // multipliers fit 32 bits, and with 256 on top the sums are positive.  The
  // tables' values are read one at a time: computing them (8 parabolas give
  // both tables exactly) took as long
  template <int NB> void StepV(NetLane* const* s, const int* sym) const {
    const int h = c.h, e = c.e;
    ALIGN(64) int16_t rh[NB][NET_MAXH], z[NB][NET_MAXH], cc[NB][NET_MAXH];
    ALIGN(64) int ax[NB][NET_MAXH], ah[NB][NET_MAXH];
    const int16_t *xv[NB], *hv[NB], *rv[NB];
    int *axp[NB], *ahp[NB];
    for( int l = 0; l<NB; l++ ) {
      xv[l] = w16[NT_E].data()+size_t(sym[l])*e; hv[l] = s[l]->h; rv[l] = rh[l];
      axp[l] = ax[l]; ahp[l] = ah[l];
    }
    const __m256i one = _mm256_set1_epi16(256), r8 = _mm256_set1_epi16(128);
    for( int g = 0; g<3; g++ ) {
      const int* B = q[NT_ZB+g].data();
      const int* tab = g<2 ? kSigT : kTanhT;
      MatVecN<NB>(wi[NT_ZX+g].data(), h, e, xv, axp);
      MatVecN<NB>(wi[NT_ZH+g].data(), h, h, g<2 ? hv : rv, ahp);
      const __m256i m0 = _mm256_set1_epi64x(M[NT_ZX+g]), m1 = _mm256_set1_epi64x(M[NT_ZH+g]), m2 = _mm256_set1_epi64x(M[NT_ZB+g]);
      const __m256i on = _mm256_set1_epi64x((1ll<<(NET_F-1))+(256ll<<NET_F)), top = _mm256_set1_epi64x((512ll<<NET_F)-1), no = _mm256_setzero_si256();
      auto sum = [&](__m256i x, __m256i y, __m256i b) {
        const __m256i t = _mm256_add_epi64(_mm256_add_epi64(_mm256_mul_epi32(m0, x), _mm256_mul_epi32(m1, y)), _mm256_add_epi64(_mm256_mul_epi32(m2, b), on));
        return _mm256_andnot_si256(_mm256_cmpgt_epi64(no, t), _mm256_blendv_epi8(t, top, _mm256_cmpgt_epi64(t, top)));
      };
      for( int l = 0; l<NB; l++ ) for( int i = 0; i<h; i += 16 ) {
        ALIGN(32) int p[16];
        ALIGN(32) int16_t v[16];
        for( int j = i; j<i+16; j += 8 ) {
          const __m256i x = _mm256_load_si256((const __m256i*)(ax[l]+j)), y = _mm256_load_si256((const __m256i*)(ah[l]+j)), b = _mm256_loadu_si256((const __m256i*)(B+j));
          const __m256i u = sum(x, y, b), w = sum(_mm256_srli_epi64(x, 32), _mm256_srli_epi64(y, 32), _mm256_srli_epi64(b, 32));
          _mm256_store_si256((__m256i*)(p+j-i), _mm256_blend_epi32(_mm256_srli_epi64(u, NET_F), _mm256_slli_epi64(w, 32-NET_F), 0xAA));
        }
        for( int j = 0; j<16; j++ ) v[j] = int16_t(tab[p[j]]);
        const __m256i t = _mm256_load_si256((const __m256i*)v);
        if( g==0 ) _mm256_store_si256((__m256i*)(z[l]+i), t);
        else if( g==2 ) _mm256_store_si256((__m256i*)(cc[l]+i), t);
        else _mm256_store_si256((__m256i*)(rh[l]+i), _mm256_srai_epi16(_mm256_add_epi16(_mm256_mullo_epi16(t, _mm256_loadu_si256((const __m256i*)(s[l]->h+i))), r8), 8));
      }
    }
    // (sums of 256 parts of -128..127: they fit 16 bits)
    for( int l = 0; l<NB; l++ ) for( int i = 0; i<h; i += 16 ) {
      __m256i* const p = (__m256i*)(s[l]->h+i);
      const __m256i zv = _mm256_load_si256((const __m256i*)(z[l]+i)), cv = _mm256_load_si256((const __m256i*)(cc[l]+i));
      const __m256i t = _mm256_add_epi16(_mm256_mullo_epi16(_mm256_sub_epi16(one, zv), _mm256_loadu_si256(p)), _mm256_mullo_epi16(zv, cv));
      _mm256_storeu_si256(p, _mm256_srai_epi16(_mm256_add_epi16(t, r8), 8));
    }
    Out<NB>(s);
  }
#endif
  template <int NB> void StepB(NetLane* const* s, const int* sym) const {
    const int h = c.h, e = c.e;
    const long long half = 1ll<<(NET_F-1);
    ALIGN(64) int16_t rh[NB][NET_MAXH];
    ALIGN(64) int ax[NB][NET_MAXH], ah[NB][NET_MAXH];
    int z[NB][NET_MAXH], cc[NB][NET_MAXH];
    const int16_t* xv[NB];
    const int16_t* hv[NB];
    const int16_t* rv[NB];
    int* axp[NB];
    int* ahp[NB];
    for( int l = 0; l<NB; l++ ) {
      xv[l] = w16[NT_E].data()+size_t(sym[l])*e; hv[l] = s[l]->h; rv[l] = rh[l];
      axp[l] = ax[l]; ahp[l] = ah[l];
    }
    for( int g = 0; g<3; g++ ) {
      const int* B = q[NT_ZB+g].data();
      MatVecN<NB>(wi[NT_ZX+g].data(), h, e, xv, axp);
      MatVecN<NB>(wi[NT_ZH+g].data(), h, h, g<2 ? hv : rv, ahp);
      const int* tab = g<2 ? kSigT : kTanhT;
      for( int l = 0; l<NB; l++ ) {
        int i = 0;
#if defined(__AVX512F__) && defined(__AVX512DQ__) && defined(__AVX512VL__)
        const __m512i m0 = _mm512_set1_epi64(M[NT_ZX+g]), m1 = _mm512_set1_epi64(M[NT_ZH+g]), m2 = _mm512_set1_epi64(M[NT_ZB+g]);
        const __m512i hf = _mm512_set1_epi64(half), lo = _mm512_set1_epi64(-256), hi = _mm512_set1_epi64(255);
        for( ; i+8<=h; i += 8 ) {
          __m512i a = _mm512_mullo_epi64(m0, _mm512_cvtepi32_epi64(_mm256_loadu_si256((const __m256i*)(ax[l]+i))));
          a = _mm512_add_epi64(a, _mm512_mullo_epi64(m1, _mm512_cvtepi32_epi64(_mm256_loadu_si256((const __m256i*)(ah[l]+i)))));
          a = _mm512_add_epi64(a, _mm512_mullo_epi64(m2, _mm512_cvtepi32_epi64(_mm256_loadu_si256((const __m256i*)(B+i)))));
          a = _mm512_srai_epi64(_mm512_add_epi64(a, hf), NET_F);
          a = _mm512_min_epi64(_mm512_max_epi64(a, lo), hi);
          const __m256i P = _mm256_add_epi32(_mm512_cvtepi64_epi32(a), _mm256_set1_epi32(256));
          const __m256i v = _mm256_i32gather_epi32(tab, P, 4);
          if( g==0 ) _mm256_storeu_si256((__m256i*)(z[l]+i), v);
          else if( g==2 ) _mm256_storeu_si256((__m256i*)(cc[l]+i), v);
          else {
            const __m256i hh = _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)(s[l]->h+i)));
            const __m256i r = _mm256_srai_epi32(_mm256_add_epi32(_mm256_mullo_epi32(v, hh), _mm256_set1_epi32(128)), 8);
            _mm_storeu_si128((__m128i*)(rh[l]+i), _mm256_cvtepi32_epi16(r));
          }
        }
#endif
        for( ; i<h; i++ ) {
          const long long a = M[NT_ZX+g]*ax[l][i]+M[NT_ZH+g]*ah[l][i]+M[NT_ZB+g]*B[i];
          const int P = ClampI(Shr(a+half, NET_F), -256, 255);
          if( g==0 ) z[l][i] = tab[P+256];
          else if( g==1 ) rh[l][i] = int16_t(Shr(tab[P+256]*s[l]->h[i]+128, 8));
          else cc[l][i] = tab[P+256];
        }
      }
    }
    for( int l = 0; l<NB; l++ ) {
      int16_t* hs = s[l]->h;
      int i = 0;
#if defined(__AVX512F__) && defined(__AVX512VL__)
      for( ; i+16<=h; i += 16 ) {
        const __m512i hh = _mm512_cvtepi16_epi32(_mm256_loadu_si256((const __m256i*)(hs+i)));
        const __m512i zz = _mm512_loadu_si512(z[l]+i), cv = _mm512_loadu_si512(cc[l]+i);
        __m512i v = _mm512_mullo_epi32(_mm512_sub_epi32(_mm512_set1_epi32(256), zz), hh);
        v = _mm512_add_epi32(v, _mm512_mullo_epi32(zz, cv));
        v = _mm512_srai_epi32(_mm512_add_epi32(v, _mm512_set1_epi32(128)), 8);
        _mm256_storeu_si256((__m256i*)(hs+i), _mm512_cvtepi32_epi16(v));
      }
#endif
      for( ; i<h; i++ ) hs[i] = int16_t(Shr((256-z[l][i])*hs[i]+z[l][i]*cc[l][i]+128, 8));
    }
    Out<NB>(s);
  }
  // the network's part of node nd's logit, 1/256 nat
  INLINE int Node(const NetLane& s, int nd) const {
    return int(Shr(M[NT_V]*Dot16(w16[NT_V].data()+nd*c.e, s.y, c.e)+M[NT_VB]*q[NT_VB][nd]+(1ll<<(NET_F-1)), NET_F));
  }
  // the bit's final logit from the bank's st
  static INLINE int Final(int st, int g, int z) { return Clip(int(Shr((long long)st*(256+g), 8))+z, ST_FLIM); }

  void Write(Wr& w) const;
  bool Read(Rd& r, const NetShape& sh);
  static void Skip(Rd& r);                       // past what Read reads
};

// Weight stream, per tensor: zero?, sign, the magnitude in unary up to 24
// (an adaptive bit per step), larger ones escaped in Elias-gamma form.
struct NetWCoder {
  enum { CAP = 24 };
  ABit zero[NT_N], sign[NT_N], un[NT_N][CAP], esc[NT_N][16];
  int Code(BitIO& io, int k, int v) {
    if( io.Bit(zero[k], v==0) ) return 0;
    const int s = io.Bit(sign[k], v<0), m = abs(v);
    int x = 1;
    while( x<CAP && io.Bit(un[k][x], m>x) ) x++;
    if( x==CAP ) {
      const int r = std::max(1, m-CAP+1);
      int nb = 0;
      while( r>>(nb+1) ) nb++;
      int b = 0;
      while( b<12 && io.Bit(esc[k][b], nb>b) ) b++;
      x = int(io.Raws(uint(r)&((1u<<b)-1), b)|(1u<<b))+CAP-1;
    }
    return s ? -x : x;
  }
};

void NetInt::Write(Wr& w) const {
  w.u8(byte(c.e/16)); w.u8(byte(c.h/16));
  for( int k = 0; k<NT_N; k++ ) w.svar(M[k]);
  std::unique_ptr<NetWCoder> wc(new NetWCoder);
  std::vector<byte> st;
  Encoder e;
  e.Start(&st);
  BitIO io;
  io.e = &e;
  for( int k = 0; k<NT_N; k++ ) for( int v : q[k] ) wc->Code(io, k, v);
  e.Finish();
  w.var(st.size());
  w.put(st);
}

void NetInt::Skip(Rd& r) {
  r.u8(); r.u8();
  for( int k = 0; k<NT_N; k++ ) r.svar();
  r.take(size_t(r.var()));
}
bool NetInt::Read(Rd& r, const NetShape& sh) {
  c = sh;
  c.e = int(r.u8())*16; c.h = int(r.u8())*16;
  if( c.e<16 || c.e>NET_MAXE || c.h<16 || c.h>NET_MAXH ) return false;
  for( int k = 0; k<NT_N; k++ ) { M[k] = r.svar(); if( M[k]< -NET_MLIM || M[k]>NET_MLIM ) return false; }
  const size_t len = size_t(r.var());
  const byte* p = r.take(len);
  std::unique_ptr<NetWCoder> wc(new NetWCoder);
  Decoder d;
  d.Start(p, p+len);
  BitIO io;
  io.d = &d;
  for( int k = 0; k<NT_N; k++ ) {
    q[k].resize(c.Size(k));
    for( int& v : q[k] ) { v = wc->Code(io, k, 0); if( abs(v)>NET_QLIM ) return false; }
  }
  Prep();
  return true;
}
