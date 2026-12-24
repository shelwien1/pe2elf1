// tabs.inc - the logistic tables and the mixer's vector primitives, all
// integer: built with integer arithmetic only, so the same on every compiler.

enum { BK_MAXLANES = 256 };     // most lanes in a segment

// ---------------------------------------------------------------------------
// Tables, built with integer arithmetic only
// ---------------------------------------------------------------------------
enum { ST_LIM = 2047, ST_FLIM = 3071 };   // the logistic domain, 1/256 nat
struct BTabs {
  word sq[2*ST_FLIM+2];        // squash: 1/65536, index x+ST_FLIM
  short st[4096];              // stretch of a 12-bit probability
  byte pq[4096];               // stretch in 40 buckets
  uint rate[1025];             // 65536/(n+1.5)
  byte nq[1024];               // the use count in 16 buckets
  uint isq[BK_MAXLANES*8+1];   // 65536/sqrt(n)
  byte mlq[401];               // the match length in 34 buckets
  BTabs() {
    // e^(-k/256) in 1/2^62: e^(-1/256) by its series, then products
    typedef unsigned __int128 u128;
    const qword one = qword(1)<<62;
    qword term = one, e1 = one;
    for( int k = 1; k<12; k++ ) { term = term/256/uint(k); if( k&1 ) e1 -= term; else e1 += term; }
    qword v = one;
    for( int k = 0; k<=ST_FLIM; k++ ) {
      // 1/(1+e^-x) in 1/65536, floor(2^16*one/(one+v)), a bit at a time: a
      // 128-bit division is a library call that MSVC's libraries do not have
      uint p = 0;
      qword rem = one;
      for( int j = 0; j<16; j++ ) { rem *= 2; p *= 2; if( rem>=one+v ) { rem -= one+v; p++; } }
      const uint hi = std::min(65535u, p);
      sq[ST_FLIM+k] = word(hi);
      sq[ST_FLIM-k] = word(std::max<uint>(1, 65536-hi));
      v = qword((u128(v)*e1)>>62);
    }
    sq[2*ST_FLIM+1] = 65535;
    int x = -ST_LIM;
    for( int p = 0; p<4096; p++ ) {
      while( x<ST_LIM && int(sq[ST_FLIM+x+1])<=p*16+8 ) x++;
      st[p] = short(x);
      pq[p] = byte(std::min(39, (x+2048)*40/4096));
    }
    for( int n = 0; n<=1024; n++ ) rate[n] = 131072/(2*n+3);
    static const int e[16] = {0, 1, 2, 3, 4, 5, 6, 8, 11, 16, 24, 32, 64, 128, 256, 1<<30};
    for( int n = 0, k = 0; n<1024; n++ ) { while( n>=e[k+1] ) k++; nq[n] = byte(k); }
    isq[0] = 0;
    for( uint n = 1; n<=BK_MAXLANES*8; n++ ) {
      qword lo = 0, hi = 65536;                                  // floor(65536/sqrt(n))
      while( lo<hi ) { const qword m = (lo+hi+1)/2; if( m*m*n<=(qword(1)<<32) ) lo = m; else hi = m-1; }
      isq[n] = uint(lo);
    }
    for( int l = 0; l<=400; l++ )
      mlq[l] = byte(l<16 ? l : l<32 ? 16+(l-16)/4 : l<64 ? 20+(l-32)/8 : l<128 ? 24+(l-64)/16 : l<400 ? 28+(l-128)/64 : 33);
  }
};
// built before main: a function-local static would test its guard on every
// use, in the coder's innermost loops
static const BTabs g_btabs;
static INLINE const BTabs& Tb() { return g_btabs; }

static INLINE int Clip(int x, int l) { return x<-l ? -l : x>l ? l : x; }

// ---------------------------------------------------------------------------
// Vectors of K inputs: an input is held as x<<16, a weight as a 32-bit value
// of which the products use the top 16 bits (1.0 = 2^28), so one pmaddwd does
// the dot product's step, and one the update's.  Sums wrap modulo 2^32.
// ---------------------------------------------------------------------------
static INLINE int BDot(const int* x, const int* w, int n) {
#if defined(__AVX512BW__)
  __m512i a = _mm512_setzero_si512();
  for( int k = 0; k<n; k += 16 ) a = _mm512_add_epi32(a, _mm512_madd_epi16(_mm512_load_si512(x+k), _mm512_load_si512(w+k)));
  return _mm512_reduce_add_epi32(a);
#elif defined(__AVX2__)
  __m256i a = _mm256_setzero_si256();
  for( int k = 0; k<n; k += 8 ) a = _mm256_add_epi32(a, _mm256_madd_epi16(_mm256_load_si256((const __m256i*)(x+k)), _mm256_load_si256((const __m256i*)(w+k))));
  __m128i s = _mm_add_epi32(_mm256_castsi256_si128(a), _mm256_extracti128_si256(a, 1));
  s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0x4E));
  return _mm_cvtsi128_si32(_mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1)));
#else
  uint a = 0;
  for( int k = 0; k<n; k++ ) a += uint((x[k]>>16)*(w[k]>>16));
  return int(a);
#endif
}
// w += (x*er) >> 2
static INLINE void BTrain(const int* x, int* w, int er, int n) {
#if defined(__AVX512BW__)
  const __m512i e = _mm512_set1_epi32(int(uint(er)<<16)), r = _mm512_set1_epi32(2);
  for( int k = 0; k<n; k += 16 )
    _mm512_store_si512(w+k, _mm512_add_epi32(_mm512_load_si512(w+k), _mm512_srai_epi32(_mm512_add_epi32(_mm512_madd_epi16(_mm512_load_si512(x+k), e), r), 2)));
#elif defined(__AVX2__)
  const __m256i e = _mm256_set1_epi32(int(uint(er)<<16)), r = _mm256_set1_epi32(2);
  for( int k = 0; k<n; k += 8 )
    _mm256_store_si256((__m256i*)(w+k), _mm256_add_epi32(_mm256_load_si256((const __m256i*)(w+k)), _mm256_srai_epi32(_mm256_add_epi32(_mm256_madd_epi16(_mm256_load_si256((const __m256i*)(x+k)), e), r), 2)));
#else
  for( int k = 0; k<n; k++ ) w[k] = int(uint(w[k])+uint(((x[k]>>16)*er+2)>>2));
#endif
}
