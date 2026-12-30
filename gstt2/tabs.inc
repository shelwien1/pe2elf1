// tabs.inc - the logistic tables and the mixer's vector primitives, all
// integer: built with integer arithmetic only, so the same on every compiler.

constexpr int BK_MAXLANES = 2048;   // most lanes in a segment (the encoder takes up to 1024 at -S 4 MB)

// Code that the host and the OpenCL device share: compiled here, and kept as
// text for the device's program (bank_cl.inc).  Integer only; i64, u64, CLZ
// and CLZ64 are defined on both sides.
typedef long long i64;
typedef unsigned long long u64;
#define CLZ(x) uint(__builtin_clz(x))
#define CLZ64(x) uint(__builtin_clzll(x))
#define SHARED_FN static INLINE
// 65536/(k+1/2), k up to 1023+4095; the device divides
struct RateTab { uint r[5120]; RateTab() { for( uint k = 0; k<5120; k++ ) r[k] = 131072/(2*k+1); } };
static const RateTab g_rate;
static INLINE uint bk_rate(uint k) { return g_rate.r[k]; }
#define BK_SHARED(...) __VA_ARGS__ static const char kBankShared[] = #__VA_ARGS__;

BK_SHARED(
  /* a use count in 16 buckets: 0..7, then two per octave */
  SHARED_FN uint bk_nq(uint n) {
    if( n<8 ) return n;
    const uint z = 31-CLZ(n);
    const uint q = 2*z+2+((n>>(z-1))&1);
    return q<15 ? q : 15;
  }
  /* a match length, up to 400, in 35 buckets: 0..15, then four per octave */
  SHARED_FN uint bk_mlq(uint l) {
    if( l<16 ) return l;
    const uint z = 31-CLZ(l);
    return 4*z+((l>>(z-2))&3);
  }
  /* a probability of full scale one that has seen u uses, and n more, e of
     them ones: the mean over all of them */
  SHARED_FN uint bk_mean(uint p, uint u, uint n, uint e, int one) {
    if( n>4095 ) { const uint s = 20-CLZ(n); n >>= s; e >>= s; }
    const i64 d = (i64)e*one-(i64)n*p;
    const i64 q = (i64)p+((d*(i64)bk_rate(u+n))>>16);
    return q<0 ? 0 : q>one ? (uint)one : (uint)q;
  }
  /* a slot's node: probability 20 bits, uses 10 (at most 255), the last two
     bits seen; acc: the ones<<16 | the uses of the epoch (at most lanes*B);
     several uses in one epoch have no order: all equal, or the
     majority last */
  SHARED_FN uint bk_node(uint v, uint acc) {
    const uint n = acc&0xFFFF;
    const uint e = acc>>16;
    const uint u = (v>>2)&1023;
    const uint k = u+n<255 ? u+n : 255;
    const uint l = n==1 ? ((v<<1)&2)|e : e==n ? 3 : e==0 ? 0 : 2*e>=n ? 1 : 2;
    return (bk_mean(v>>12, u, n, e, (1<<20)-1)<<12)|(k<<2)|l;
  }
  /* a map entry: probability 22 bits, uses 10.  Of n uses e were ones: an
     entry of the nodes' map may have all of an epoch's bits, lanes*B*8,
     more than 16 bits hold */
  SHARED_FN uint bk_map(uint v, uint n, uint e) {
    const uint u = (v&1023)+n;
    return (bk_mean(v>>10, v&1023, n, e, (1<<22)-1)<<10)|(u<1023 ? u : 1023);
  }
  /* an entry of the final maps, 16 bits: moves by 1/64 a use at most */
  SHARED_FN uint bk_apm(uint a, uint acc) { return bk_mean(a, 64, acc&0xFFFF, acc>>16, 65535); }
  /* hashes: a context from its fields, the second half's slot, the final
     maps' third context */
  SHARED_FN uint bk_mix(uint h, uint v) { h = (h^v)*0x9E3779B1u; return h^(h>>15); }
  SHARED_FN uint bk_fin(uint h) { h *= 0x2D0A4C75u; return h^(h>>13); }
  SHARED_FN uint bk_h2(uint h, uint c0) { h = (h+c0)*0x9E3779B1u; return bk_fin(h^(h>>15)); }
  SHARED_FN uint bk_tag(uint h) { return (h&0xFFFF) ? (h&0xFFFF) : 1; }
  SHARED_FN uint bk_ah2(uint c21, uint c0) { return (c21*0x9E3779B1u+c0*0x2F0F3D35u)>>16; }
  SHARED_FN uint bk_mhash(uint x) { return (x^(x>>15))*0x9E3779B1u; }
  /* the bytes of the epoch that starts at step t: 1 at first, doubling at
     t = 128, 256, 512... up to B, while the models learn fastest */
  SHARED_FN uint bk_epoch(uint t, uint B) {
    uint e = 1;
    while( e<B && e*128<=t ) e *= 2;
    return e;
  }
  /* the current word */
  SHARED_FN uint bk_word(uint w, uint lc) { return (w+lc+1)*0x6F4F2A45u; }
  /* the mixers' weights: an epoch sums its gradients, each input times error,
     and a weight row steps once: rate lr/1000 over the square root of the
     row's uses in the epoch (isq: 65536/sqrt(n>>2*bk_isqs(n))).  s: BRule's
     shift, lim: its limit */
  SHARED_FN int bk_grad(int x, int e, int s) { return (x*(e>>1)+(64<<s))>>(7+s); }
  SHARED_FN uint bk_isqs(uint n) { return n<1024 ? 0 : (23-CLZ(n))/2; }
  SHARED_FN uint bk_wrate(uint isq, uint sh, uint lr) { return ((isq>>sh)*lr*64/125)<<3; }
  SHARED_FN int bk_wstep(int w, int g, uint r, int s, int lim) {
    const i64 z = (i64)w+(((i64)g*(int)r+(32768>>s))>>(16-s));
    return !lim ? (int)z : z>lim ? lim : z<-lim ? -lim : (int)z;
  }
  /* The first layer's rows take RMSProp's steps instead: a row's V, the
     running mean of its gradients' mean square (a gradient is a sum at
     2^(s-16)), in 2^-32; each epoch V goes 5/256 of the way to the new one,
     and the row steps at the rate 0.012*lr/18 over sqrt(V+0.001), lr the
     configuration's.  bk_rsq: a gradient's part of the row's sum of squares
     (clamped, so that a row of up to 64 inputs sums below 2^(50-2s)),
     bk_rv: V after one of d inputs, bk_rsh and bk_risq: the shift and the
     place in isq of V+0.001, bk_rrate: the rate as bk_wstep takes it */
  SHARED_FN u64 bk_rsq(int g, int s) {
    const uint a = (g<0 ? 0u-(uint)g : (uint)g)>>6, z = (1u<<(22-s))-1, b = a<z ? a : z;
    return (u64)b*b;
  }
  SHARED_FN u64 bk_rv(u64 v, u64 sq, int s, uint d) {
    const u64 m = (sq<<(2*s+12))/d;
    const i64 x = (i64)(m-v);
    return (u64)((i64)v+(x>>8)*5);
  }
  SHARED_FN uint bk_rsh(u64 v) { return (63-CLZ64(v+4294967))/2-4; }
  SHARED_FN uint bk_risq(u64 v, uint sh) { return (uint)((v+4294967)>>(2*sh)); }
  SHARED_FN uint bk_rrate(uint isq, uint sh, uint lr) { const u64 r = ((u64)isq*lr*178957)>>sh; return r<0x7FFFFFFF ? (uint)r : 0x7FFFFFFFu; }
)

// ---------------------------------------------------------------------------
// Tables, built with integer arithmetic only
// ---------------------------------------------------------------------------
enum { ST_LIM = 2047, ST_FLIM = 3071 };   // the logistic domain, 1/256 nat
struct BTabs {
  word sq[2*ST_FLIM+2];        // squash: 1/65536, index x+ST_FLIM
  short st[4096];              // stretch of a 12-bit probability
  word pq[4096];               // stretch in 40 buckets
  word nq[1024];               // a slot's node, its low 10 bits: the row of the map |
                               // the class for the confidence set<<12 | used<<15
  uint isq[1024];              // 65536/sqrt(n)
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
      pq[p] = word(std::min(39, (x+2048)*40/4096));
    }
    for( uint v = 0; v<1024; v++ ) {
      const uint u = v>>2;
      nq[v] = word(((v&3)*16+bk_nq(u))*40|(u==0 ? 0 : u<3 ? 1 : u<8 ? 2 : 3)<<12|(u ? 1 : 0)<<15);
    }
    isq[0] = 0;
    for( uint n = 1; n<1024; n++ ) {
      qword lo = 0, hi = 65536;                                  // floor(65536/sqrt(n))
      while( lo<hi ) { const qword m = (lo+hi+1)/2; if( m*m*n<=(qword(1)<<32) ) lo = m; else hi = m-1; }
      isq[n] = uint(lo);
    }
  }
};
// built before main: a function-local static would test its guard on every
// use, in the coder's innermost loops
static const BTabs g_btabs;
static INLINE const BTabs& Tb() { return g_btabs; }

static INLINE int Clip(int x, int l) { return x<-l ? -l : x>l ? l : x; }

// ---------------------------------------------------------------------------
// A row of the mixer's 32-bit weights takes its step, bk_wstep, and the
// gradients g are zeroed
// ---------------------------------------------------------------------------
static INLINE void BStep(int* g, int* w, uint r, int n, int s, int lim) {
#if defined(__AVX512BW__)
  if( lim ) {
    const __m512i q = _mm512_set1_epi64(r), h = _mm512_set1_epi64(32768>>s), hi = _mm512_set1_epi64(lim), lo = _mm512_set1_epi64(-lim);
    const __m128i c = _mm_cvtsi32_si128(16-s);
    for( int k = 0; k<n; k += 16 ) {
      const __m512i v = _mm512_load_si512(g+k), x = _mm512_load_si512(w+k);
      auto step = [&](__m512i g1, __m512i w1) {
        const __m512i z = _mm512_add_epi64(w1, _mm512_sra_epi64(_mm512_add_epi64(_mm512_mul_epi32(g1, q), h), c));
        return _mm512_min_epi64(_mm512_max_epi64(z, lo), hi);
      };
      const __m512i a = step(v, _mm512_srai_epi64(_mm512_slli_epi64(x, 32), 32)), b = step(_mm512_srli_epi64(v, 32), _mm512_srai_epi64(x, 32));
      _mm512_store_si512(w+k, _mm512_mask_blend_epi32(0xAAAA, a, _mm512_slli_epi64(b, 32)));
      _mm512_store_si512(g+k, _mm512_setzero_si512());
    }
    return;
  }
  const __m512i q = _mm512_set1_epi64(r), h = _mm512_set1_epi64(32768);
  for( int k = 0; k<n; k += 16 ) {
    const __m512i v = _mm512_load_si512(g+k);
    const __m512i a = _mm512_srli_epi64(_mm512_add_epi64(_mm512_mul_epi32(v, q), h), 16), b = _mm512_slli_epi64(_mm512_add_epi64(_mm512_mul_epi32(_mm512_srli_epi64(v, 32), q), h), 16);
    _mm512_store_si512(w+k, _mm512_add_epi32(_mm512_load_si512(w+k), _mm512_mask_blend_epi32(0xAAAA, a, b)));
    _mm512_store_si512(g+k, _mm512_setzero_si512());
  }
#elif defined(__AVX2__)
  if( lim ) {
    // (|g*r| < 2^58: 2^62 more makes the shift a logical one)
    const __m256i q = _mm256_set1_epi64x(r), h = _mm256_set1_epi64x((1ll<<62)+(32768>>s)), m = _mm256_set1_epi64x(1ll<<62>>(16-s));
    const __m256i hi = _mm256_set1_epi64x(lim), lo = _mm256_set1_epi64x(-lim);
    const __m128i c = _mm_cvtsi32_si128(16-s);
    for( int k = 0; k<n; k += 8 ) {
      const __m256i v = _mm256_load_si256((const __m256i*)(g+k)), x = _mm256_load_si256((const __m256i*)(w+k));
      auto step = [&](__m256i g1, __m256i w1) {
        __m256i z = _mm256_add_epi64(w1, _mm256_sub_epi64(_mm256_srl_epi64(_mm256_add_epi64(_mm256_mul_epi32(g1, q), h), c), m));
        z = _mm256_blendv_epi8(z, hi, _mm256_cmpgt_epi64(z, hi));
        return _mm256_blendv_epi8(z, lo, _mm256_cmpgt_epi64(lo, z));
      };
      const __m256i sg = _mm256_srai_epi32(x, 31);         // (the weights in 64 bits)
      const __m256i a = step(v, _mm256_blend_epi32(x, _mm256_slli_epi64(sg, 32), 0xAA)), b = step(_mm256_srli_epi64(v, 32), _mm256_blend_epi32(_mm256_srli_epi64(x, 32), sg, 0xAA));
      _mm256_store_si256((__m256i*)(w+k), _mm256_blend_epi32(a, _mm256_slli_epi64(b, 32), 0xAA));
      _mm256_store_si256((__m256i*)(g+k), _mm256_setzero_si256());
    }
    return;
  }
  const __m256i q = _mm256_set1_epi64x(r), h = _mm256_set1_epi64x(32768);
  for( int k = 0; k<n; k += 8 ) {
    const __m256i v = _mm256_load_si256((const __m256i*)(g+k));
    const __m256i a = _mm256_srli_epi64(_mm256_add_epi64(_mm256_mul_epi32(v, q), h), 16), b = _mm256_slli_epi64(_mm256_add_epi64(_mm256_mul_epi32(_mm256_srli_epi64(v, 32), q), h), 16);
    _mm256_store_si256((__m256i*)(w+k), _mm256_add_epi32(_mm256_load_si256((const __m256i*)(w+k)), _mm256_blend_epi32(a, b, 0xAA)));
    _mm256_store_si256((__m256i*)(g+k), _mm256_setzero_si256());
  }
#else
  for( int k = 0; k<n; k++ ) { w[k] = bk_wstep(w[k], g[k], r, s, lim); g[k] = 0; }
#endif
}
