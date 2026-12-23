// cm.inc - the optional adaptive stage (an extension; the document's
// predictor is the static network alone).  The network's byte distribution
// is split into the 8 binary decisions of the byte, and each decision is
// mixed, in the logistic domain, with small adaptive context models of the
// chunk coded so far (orders 0-4 and 6, and a match model), then refined by
// two APM/SSE stages, as in coder0-style CM coders.  It adapts to what the
// static network cannot: the statistics of this particular stretch of data.
//
// Everything here is integer arithmetic with fixed tables, so the encoder
// and the decoder compute the same probabilities on any compiler.  The state
// restarts at every chunk: chunks stay independently decodable.

// squash(x) = 4096/(1+e^(-x/256)), x in [-2047,2047], from a 33-point
// table with linear interpolation; stretch is its exact integer inverse.
static int g_sq_tab[33] = {
  1, 2, 3, 6, 10, 16, 27, 45, 73, 120, 194, 310, 488, 747, 1101, 1546,
  2047, 2549, 2994, 3348, 3607, 3785, 3901, 3975, 4024, 4050, 4068, 4079,
  4085, 4089, 4092, 4093, 4094};
static INLINE int Squash(int x) {
  if( x>2047 ) x = 2047;
  if( x<-2047 ) x = -2047;
  const int w = x&127, j = (x>>7)+16;
  return (g_sq_tab[j]*(128-w)+g_sq_tab[j+1]*w+64)>>7;
}
static short g_st_tab[4096];
static struct StretchInit {
  StretchInit() {
    int pi = 0;
    for( int x = -2047; x<=2047; x++ ) {
      const int v = Squash(x);
      for( int j = pi; j<=v; j++ ) g_st_tab[j] = short(x);
      pi = v+1;
    }
    for( int j = pi; j<4096; j++ ) g_st_tab[j] = 2047;
  }
} g_stretch_init;
static INLINE int Stretch(int p) { return g_st_tab[p]; }

// 65536/(n+1.5): the adaptive counters' rate for their first uses
static uint g_rate[1024];
static struct RateInit {
  RateInit() { for( int n = 0; n<1024; n++ ) g_rate[n] = uint(65536*2/(2*n+3)); }
} g_rate_init;

// Probability (22 bits) and use count (10 bits) in one word; the rate is
// 1/(n+1.5) until n reaches the limit.
static INLINE int CtrP(uint s) { return int(s>>20); }   // 12 bits
static INLINE void CtrUpdate(uint& s, int y, uint limit) {
  const uint n = s&1023;
  const int p = int(s>>10);
  const int t = y ? (1<<22)-1 : 0;
  const int np = p+int((int64_t(t-p)*g_rate[n])>>16);
  s = (uint(np)<<10)|(n<limit ? n+1 : n);
}
static const uint CTR_INIT = (1u<<31);   // p = 1/2, n = 0

// APM: maps a probability, in a context, to a refined one; 33 buckets over
// the stretched input, interpolated, the nearer one updated.
struct APM {
  std::vector<word> t;
  int idx = 0;
  void Init(int n) {
    t.resize(size_t(n)*33);
    for( int i = 0; i<n; i++ )
      for( int j = 0; j<33; j++ ) t[i*33+j] = word(Squash((j-16)*128)*16);
  }
  INLINE int P(int pr, int cx);
  INLINE void Update(int y, int rate);
};
// the lookup, and the bucket to update in idx (lcm.inc defers the update)
static INLINE int ApmAt(const APM& a, int pr, int cx, int& idx) {
  const int s = Stretch(pr)+2048, w = s&127, j = (s>>7)+cx*33;
  idx = w>=64 ? j+1 : j;
  return (a.t[j]*(128-w)+a.t[j+1]*w)>>11;
}
static INLINE void ApmUpd(APM& a, int idx, int y, int rate) {
  const int g = (y<<16)+(y<<rate)-y-y;
  a.t[idx] = word(a.t[idx]+((g-a.t[idx])>>rate));
}
INLINE int APM::P(int pr, int cx) { return ApmAt(*this, pr, cx, idx); }
INLINE void APM::Update(int y, int rate) { ApmUpd(*this, idx, y, rate); }

// hash table size for a chunk: about 6 bit contexts per entry, 2^16..2^22
static int CMHashBits(uint csize) { return std::max(16, std::min(22, ilog2up(std::max<uint>(csize, 1)*6))); }

struct CMOpt {
  int lr = 6;          // mixer learning rate, /2^14 per unit of err*input
  int limit = 255;     // counter adaptation limit
  int hbits = 0;       // hash table bits (0: from the chunk size)
};

enum { CM_NIN = 10 };  // network, o0, o1, o2, o3, o4, o6, match, bias, network SSE

struct CM {
  CMOpt O;
  int hb = 18;
  std::vector<uint> t0, t1, th[4];          // o0, o1, o2/o3/o4/o6
  std::vector<uint> mt;                      // match model: hash -> position
  uint mctr[64];
  std::vector<int> wts, wts2;                // mixer weights, 16.16
  APM a1, a2, an;
  std::vector<byte> buf;
  uint pos = 0, mptr = 0, mlen = 0;
  uint h[4] = {};                             // context hashes, x256
  int c0 = 1;

  void Init(const CMOpt& o, uint csize) {
    O = o;
    hb = o.hbits ? o.hbits : CMHashBits(csize);
    t0.assign(256, CTR_INIT);
    t1.assign(65536, CTR_INIT);
    for( auto& t : th ) t.assign(size_t(1)<<hb, CTR_INIT);
    mt.assign(size_t(1)<<std::max(12, hb-4), 0);
    for( auto& m : mctr ) m = CTR_INIT;
    wts.assign(256*CM_NIN, 0);
    for( int i = 0; i<256; i++ ) wts[i*CM_NIN] = 65536;
    wts2.assign(2048*CM_NIN, 0);
    for( int i = 0; i<2048; i++ ) wts2[i*CM_NIN] = 65536;
    a1.Init(256);
    a2.Init(65536);
    an.Init(65536);
    buf.assign(std::max<uint>(csize, 1), 0);
    pos = mptr = mlen = 0;
    memset(h, 0, sizeof(h));
    c0 = 1;
  }

  // the byte's context: order-k hashes and the match model
  void NewByte() {
    const uint m = (1u<<hb)-1;
    static const int ord[4] = {2, 3, 4, 6};
    for( int k = 0; k<4; k++ ) {
      uint x = 0;
      for( int j = 1; j<=ord[k]; j++ ) x = (x+(pos>=uint(j) ? buf[pos-j] : 0)+1)*0x2F0F3D35u;
      x ^= x>>15;
      h[k] = ((x*(k*2+1)) << 8)&m;
    }
    // match model on the last 5 bytes
    if( mlen && mptr<pos && buf[mptr]==buf[pos-1] ) { mlen++; mptr++; }
    else mlen = 0;
    if( pos>=5 ) {
      uint x = 0;
      for( int j = 1; j<=5; j++ ) x = (x+buf[pos-j]+1)*0x3C6EF372u;
      const uint hi = (x>>8)&uint(mt.size()-1);
      if( !mlen ) {
        const uint cand = mt[hi];
        if( cand ) {
          uint l = 0;
          while( l<32 && l<cand && buf[cand-1-l]==buf[pos-1-l] ) l++;
          if( l>=5 ) { mlen = l; mptr = cand; }
        }
      }
      mt[hi] = pos;
    }
    if( mlen>60 ) mlen = 60;
  }

  // st: the network's stretched P(1) for this bit; returns P(1), 12 bits
  int inp[CM_NIN];
  uint *s0, *s1, *sh[4], *sm;
  int pmix, wbase, pm1, pm2, wbase2;
  INLINE int Predict(int stnet, int bitpos) {
    const int c1 = pos ? buf[pos-1] : 0;
    s0 = &t0[c0];
    s1 = &t1[(c1<<8)|c0];
    for( int k = 0; k<4; k++ ) sh[k] = &th[k][h[k]+c0];
    inp[0] = stnet;
    inp[1] = Stretch(CtrP(*s0));
    inp[2] = Stretch(CtrP(*s1));
    for( int k = 0; k<4; k++ ) inp[3+k] = Stretch(CtrP(*sh[k]));
    sm = 0;
    inp[7] = 0;
    if( mlen ) {
      const int pb = buf[mptr];
      if( ((pb+256)>>(8-bitpos))==c0 ) {
        const int eb = (pb>>(7-bitpos))&1;
        sm = &mctr[std::min<uint>(mlen, 31)*2+eb];
        inp[7] = Stretch(CtrP(*sm));
      }
    }
    inp[8] = 256;
    inp[9] = Stretch(an.P(Squash(stnet), c0|(c1<<8)));
    wbase = c0*CM_NIN;
    int64_t dot = 0;
    for( int i = 0; i<CM_NIN; i++ ) dot += int64_t(inp[i])*wts[wbase+i];
    int x = int(dot>>16);
    pm1 = Squash(x);
    {
      // second weight set: bit position, network confidence, match state;
      // the two mixers are averaged in the logistic domain
      const int conf = std::min(15, abs(stnet)>>7);
      wbase2 = ((bitpos*16+conf)*2+(sm!=0))*CM_NIN;
      int64_t d2 = 0;
      for( int i = 0; i<CM_NIN; i++ ) d2 += int64_t(inp[i])*wts2[wbase2+i];
      const int x2 = int(d2>>16);
      pm2 = Squash(x2);
      pmix = Squash((std::max(-2047, std::min(2047, x))+std::max(-2047, std::min(2047, x2)))>>1);
    }
    const int pa = a1.P(pmix, c0), pb2 = a2.P(pmix, c0|(c1<<8));
    int p = (2*pmix+pa+pb2+2)>>2;
    return std::max(1, std::min(4095, p));
  }

  INLINE void Update(int y) {
    const int err = ((y<<12)-pm1)*O.lr;
    for( int i = 0; i<CM_NIN; i++ ) wts[wbase+i] += (inp[i]*err)>>14;
    const int e2 = ((y<<12)-pm2)*O.lr;
    for( int i = 0; i<CM_NIN; i++ ) wts2[wbase2+i] += (inp[i]*e2)>>14;
    an.Update(y, 6);
    CtrUpdate(*s0, y, O.limit);
    CtrUpdate(*s1, y, O.limit);
    for( int k = 0; k<4; k++ ) CtrUpdate(*sh[k], y, O.limit);
    if( sm ) CtrUpdate(*sm, y, 1023);
    a1.Update(y, 7);
    a2.Update(y, 7);
    c0 = (c0<<1)|y;
  }

  // Codes (or, dec=1, decodes) one byte; F[256] are the network's
  // frequencies, 0 outside the segment's alphabet.  Returns the byte.
  int Code(Rangecoder& rc, const uint* F, int c, int dec) {
    uint64_t S[512];
    for( int i = 0; i<256; i++ ) S[256+i] = F[i];
    for( int k = 255; k>=1; k-- ) S[k] = S[2*k]+S[2*k+1];
    NewByte();
    c0 = 1;
    for( int b = 0; b<8; b++ ) {
      const uint64_t a0 = S[2*c0], a1s = S[2*c0+1];
      int y;
      if( !a0 || !a1s ) {      // only one branch holds alphabet symbols
        y = a1s ? 1 : 0;
        c0 = (c0<<1)|y;
        continue;
      }
      int pn = int((a1s*4096+(a0+a1s)/2)/(a0+a1s));
      pn = std::max(1, std::min(4095, pn));
      const int p = Predict(Stretch(pn), b);
      const uint f0 = uint(4096-p)<<3;   // P(0), 15 bits
      y = dec ? 0 : (c>>(7-b))&1;
      y = (int)rc.rc_BProcess(f0, y);
      Update(y);
    }
    const int out = c0&255;
    buf[pos++] = byte(out);
    return out;
  }
};
