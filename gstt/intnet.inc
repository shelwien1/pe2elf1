// intnet.inc - the frozen network as it is stored and run for coding:
// integer weights in {0,+-1,+-2,+-4}, power-of-two shifts, int8 activations.
//
// Inference is exact integer arithmetic (document 4.5, G5): every product
// and partial sum of a term is a small integer, held in float lanes where it
// is exact (|B| < 2^24 is checked at export), then converted to int32 and
// shifted into the layer's accumulator.  The encoder and the decoder run this
// same function on the same integers, so their distributions agree bit for
// bit whatever the compiler or the summation order.

// 2^20 * 2^(-r/16): the base-2 softmax table (logits are in 1/16 bit)
static const uint kExpT[16] = {
  1048576, 1004120, 961548, 920782, 881744, 844361, 808563, 774282,
  741455, 710020, 679917, 651091, 623487, 597053, 571740, 547500};

// the frequency of a logit d below the largest, in 1/16 bit: 2^20 *
// 2^-d/16, plus 1 as the floor
static INLINE uint ExpFreq(int d) {
  const int e = d>>4;
  return (e>20 ? 0 : kExpT[d&15]>>e)+1;
}

// One lane's distribution over the alphabet al[0..na).  Returns the total
// (< 2^29), which the range coder takes as it is - no normalization step.
static INLINE uint LogitFreqs(const int* z, const byte* al, int na, uint* f) {
  static_assert(LUNIT==4, "ExpFreq takes 1/16 bit");
  int zmax = -(1<<30);
  for( int i = 0; i<na; i++ ) zmax = std::max(zmax, z[al[i]*LANES]);
  uint tot = 0;
  for( int i = 0; i<na; i++ ) tot += f[i] = ExpFreq(zmax-z[al[i]*LANES]);
  return tot;
}

// the symbol whose interval holds the decoder's value, coded (decoded)
static INLINE int DecodeSym(Rangecoder& rc, const uint* f, int na, uint tot) {
  const uint v = rc.rc_GetFreq(tot);
  uint lo = 0;
  int k = 0;
  while( k<na-1 && lo+f[k]<=v ) lo += f[k++];
  rc.rc_Process(lo, f[k], tot);
  return k;
}

static INLINE v16i ShiftV(v16i x, int s) { return s>=0 ? x<<s : x>>(-s); }

struct IntScratch {
  AVec<v16f> X[2], T[2], B;
  AVec<v16i> acc;
  void Init(int maxsz) {
    for( int i = 0; i<2; i++ ) { X[i].resize(maxsz); T[i].resize(maxsz); }
    B.resize(maxsz);
    acc.resize(maxsz);
  }
};

// Adaptive bit model: P(0) in 15 bits for rc_BProcess, adapting at rate
// 1/(n+1.5) for its first uses and 1/32 after (state-counted, integer only).
struct BitModel {
  uint p = SCALE/2, n = 0;
  INLINE int Code(Rangecoder& rc, int bit) {
    bit = rc.rc_BProcess(std::min(std::max(p, 64u), uint(SCALE-64)), bit);
    static const int kDiv[30] = {   // 65536/(n+1.5)
      43690, 26214, 18724, 14563, 11915, 10082, 8738, 7710, 6898, 6241,
      5698, 5242, 4854, 4519, 4228, 3971, 3744, 3542, 3360, 3196, 3048,
      2912, 2788, 2674, 2570, 2473, 2383, 2299, 2221, 2148};
    const int t = bit ? 0 : SCALE, d = n<30 ? kDiv[n] : 2048;
    p = uint(int(p)+(((t-int(p))*d)>>16));
    if( n<30 ) n++;
    return bit;
  }
};

// Contexts: cls = layer*MAXN+mode; nb = bit length of |v| (capped at 4),
// the larger of the left and upper neighbours'; and the bucket of the mean
// magnitude so far in this matrix (matrices differ in scale).  A weight is:
// zero?  then sign, then its magnitude index (log2|v| on power-of-two grids,
// |v|-1 on linear ones) in unary, each "larger" bit with its own model up to
// the 12th.
struct WeightCoder {
  static const int NCLS = 16*MAXN, NCX = 8*5;
  BitModel zero[NCLS][NCX], sign[NCLS][9], mag[NCLS][12][NCX];
  static INLINE int Nb(int v) { v = abs(v); return v==0 ? 0 : (v==1 ? 1 : (v<4 ? 2 : (v<8 ? 3 : 4))); }
  static INLINE int Sg(int v) { return v==0 ? 0 : (v>0 ? 1 : 2); }
  void Matrix(Rangecoder& rc, int8_t* w, int rows, int cols, int cls, int qmax, int dec) {
    const bool lin = QLin(qmax);
    const int top = lin ? qmax-1 : log2i(qmax);
    int sum = 0, cnt = 0;
    for( int r = 0; r<rows; r++ )
      for( int c = 0; c<cols; c++ ) {
        const int lf = c ? w[r*cols+c-1] : 0, up = r ? w[(r-1)*cols+c] : 0;
        const int avg = cnt ? (sum*4+2)/(cnt+1) : -1;
        const int bk = avg<0 ? 0 : std::min(7, 1+log2i(avg+1));
        const int cx = bk*5+std::max(Nb(lf), Nb(up));
        int v = dec ? 0 : w[r*cols+c];
        if( zero[cls][cx].Code(rc, v!=0) ) {
          const int s = sign[cls][Sg(lf)*3+Sg(up)].Code(rc, v<0);
          const int a = abs(v), idx = dec ? 0 : (lin ? a-1 : log2i(a));
          int m = 0;
          while( m<top && mag[cls][std::min(m, 11)][cx].Code(rc, idx>m) ) m++;
          const int mg = lin ? m+1 : 1<<m;
          v = s ? -mg : mg;
        } else v = 0;
        w[r*cols+c] = int8_t(v);
        sum += abs(v);
        cnt++;
      }
  }
};

struct IntNet {
  NetCfg cfg;
  ModePlan plan[MAXL][MAXN];
  int K[MAXL], mb[MAXL], maxsz, lq;
  std::vector<std::vector<int8_t>> q;     // per matrix, rows x cols
  std::vector<SpMat<float>> sp;
  std::vector<int> gk[MAXL], bias[MAXL];
  int gb[MAXL], o[MAXL];

  int Mat(int l, int k, int n, int g) const {
    return mb[l]+(k*cfg.L[l].N+n)*cfg.L[l].G+g;
  }

  // plans, sparse matrices and the range checks; false if inconsistent
  bool Finalize() {
    lq = log2i(cfg.qmax);
    maxsz = NIN;
    int m = 0;
    for( int l = 0; l<cfg.nl; l++ ) {
      LayerCfg& L = cfg.L[l];
      L.K = K[l];
      if( L.N<1 || L.N>MAXN || L.G<1 ) return false;
      if( l==0 && L.insz()!=NIN ) return false;
      if( l==cfg.nl-1 && L.outsz()!=NSYM ) return false;
      if( l>0 && L.insz()!=cfg.L[l-1].outsz() ) return false;
      for( int n = 0; n<L.N; n++ ) {
        if( !MakePlan(plan[l][n], L, n) ) return false;
        maxsz = std::max(maxsz, std::max(plan[l][n].in_size, plan[l][n].out_size));
      }
      mb[l] = m;
      m += K[l]*L.N*L.G;
      if( (int)gk[l].size()!=K[l] ) return false;
      if( L.bias && (int)bias[l].size()!=L.outsz() ) return false;
    }
    if( (int)q.size()!=m ) return false;
    sp.resize(m);
    for( int l = 0; l<cfg.nl; l++ ) {
      const LayerCfg& L = cfg.L[l];
      double xmax = l ? ACT_MAX : 1;
      double accb = L.bias ? ldexp(double(ACT_MAX), gb[l]) : 0;
      for( int k = 0; k<K[l]; k++ ) {
        double bnd = xmax;
        for( int n = 0; n<L.N; n++ ) {
          int rmax = 0;
          for( int g = 0; g<L.G; g++ ) {
            const int mi = Mat(l, k, n, g);
            const int rows = L.b[n], cols = L.a[n];
            if( (int)q[mi].size()!=rows*cols ) return false;
            for( int r = 0; r<rows; r++ ) {
              int s = 0;
              for( int c = 0; c<cols; c++ ) s += abs(q[mi][r*cols+c]);
              rmax = std::max(rmax, s);
            }
            sp[mi].Build(q[mi].data(), rows, cols, cols, 1);
          }
          bnd *= rmax;
        }
        if( bnd>=16777216.0 ) return false;
        accb += ldexp(bnd, gk[l][k]);
      }
      if( accb>=2147483647.0 ) return false;
    }
    return true;
  }

  // The 16 lanes of X (NIN input bits as floats) -> z (NSYM logits, 1/16 bit)
  void Forward(const v16f* X0, v16i* z, IntScratch& S) const {
    const v16f* X = X0;
    for( int l = 0; l<cfg.nl; l++ ) {
      const LayerCfg& L = cfg.L[l];
      const int osz = L.outsz(), last = l==cfg.nl-1;
      v16i* acc = last ? z : S.acc.data();
      memset((void*)acc, 0, osz*sizeof(v16i));
      for( int k = 0; k<K[l]; k++ ) {
        const v16f* cur = X;
        for( int n = 0; n<L.N; n++ ) {
          const ModePlan& P = plan[l][n];
          v16f* dst = n==L.N-1 ? S.B.data() : S.T[n&1].data();
          for( const Run& r : P.runs )
            ModeMul<0>(sp[Mat(l, k, n, r.g)], P.b, cur+r.xb, dst+r.yb, FibFwd(P, r));
          cur = dst;
        }
        const int g = gk[l][k];
        for( int e = 0; e<osz; e++ )
          acc[e] += ShiftV(__builtin_convertvector(cur[e], v16i), g);
      }
      if( L.bias )
        for( int e = 0; e<osz; e++ ) acc[e] += ShiftV(vset(bias[l][e]), gb[l]);
      const int sh = o[l], hi = last ? int(LOGIT_MAX) : int(ACT_MAX);
      const v16i rnd = vset(sh>0 ? 1<<(sh-1) : 0);
      v16f* y = last ? 0 : S.X[l&1].data();
      for( int e = 0; e<osz; e++ ) {
        v16i a = acc[e];
        if( !last ) a = a>0 ? a : vset(0);
        a = sh>0 ? (a+rnd)>>sh : a<<(-sh);
        a = a>hi ? vset(hi) : a;
        a = a<-hi ? vset(-hi) : a;
        if( last ) acc[e] = a;
        else y[e] = __builtin_convertvector(a, v16f);
      }
      X = y;
    }
  }

  // ---- storage -----------------------------------------------------------

  // The weights as one stream with adaptive binary models, the way coder0
  // stores its own network (tf/weights_io_compressed.inc, FX2TFWC2: adaptive
  // bit probabilities in a range coder, symbols as small binary trees), here
  // with coder0's range coder and binary contexts from the matrix: the layer
  // and mode, and the left and upper neighbours of the weight.  Encoder and
  // decoder run this same function; dec=1 fills q.
  void CodeWeights(Rangecoder& rc, std::vector<std::vector<int8_t>>& Q, int dec) const {
    WeightCoder wc;
    size_t mi = 0;
    for( int l = 0; l<cfg.nl; l++ ) {
      const LayerCfg& L = cfg.L[l];
      for( int k = 0; k<K[l]; k++ )
        for( int n = 0; n<L.N; n++ )
          for( int g = 0; g<L.G; g++, mi++ )
            wc.Matrix(rc, Q[mi].data(), L.b[n], L.a[n], std::min(l, 15)*MAXN+n, cfg.qmax, dec);
    }
  }

  void Write(Wr& w) const {
    w.u8(cfg.nl);
    w.u8(cfg.qmax);
    for( int l = 0; l<cfg.nl; l++ ) {
      const LayerCfg& L = cfg.L[l];
      w.u8(L.N);
      for( int n = 0; n<L.N; n++ ) { w.var(L.a[n]); w.var(L.b[n]); }
      w.var(K[l]);
      w.var(L.G);
      w.u8(L.bias);
      w.svar(o[l]);
      if( L.bias ) w.svar(gb[l]);
      for( int k = 0; k<K[l]; k++ ) w.svar(gk[l][k]);
    }
    // weights: one adaptive range-coded stream (see WeightCoder)
    std::vector<byte> st;
    Rangecoder rc;
    rc.StartEncode(&st);
    std::vector<std::vector<int8_t>> qq = q;
    CodeWeights(rc, qq, 0);
    rc.FinishEncode();
    w.var(st.size());
    w.put(st);
    for( int l = 0; l<cfg.nl; l++ )
      if( cfg.L[l].bias ) for( int v : bias[l] ) w.u8(byte(int8_t(v)));
  }

  bool Read(Rd& r) {
    memset(&cfg, 0, sizeof(cfg));
    cfg.nl = r.u8();
    cfg.qmax = r.u8();
    if( cfg.nl<1 || cfg.nl>MAXL || cfg.qmax<1 || cfg.qmax>127 || (!QLin(cfg.qmax) && cfg.qmax>64) ) return false;
    lq = log2i(cfg.qmax);
    size_t nm = 0;
    for( int l = 0; l<cfg.nl; l++ ) {
      LayerCfg& L = cfg.L[l];
      L.N = r.u8();
      if( L.N<1 || L.N>MAXN ) return false;
      for( int n = 0; n<L.N; n++ ) {
        L.a[n] = (int)r.var(); L.b[n] = (int)r.var();
        if( L.a[n]<1 || L.a[n]>4096 || L.b[n]<1 || L.b[n]>4096 ) return false;
      }
      K[l] = (int)r.var();
      L.G = (int)r.var();
      L.bias = r.u8();
      if( K[l]>100000 || L.G<1 || L.G>65536 ) return false;
      o[l] = (int)r.svar();
      gb[l] = L.bias ? (int)r.svar() : 0;
      if( o[l]<-31 || o[l]>31 || gb[l]<-31 || gb[l]>31 ) return false;
      gk[l].resize(K[l]);
      for( int k = 0; k<K[l]; k++ ) {
        gk[l][k] = (int)r.svar();
        if( gk[l][k]<-31 || gk[l][k]>31 ) return false;
      }
      nm += size_t(K[l])*L.N*L.G;
    }
    size_t len = r.var();
    const byte* st = r.take(len);
    Rangecoder rc;
    rc.StartDecode(st, st+len);
    q.assign(nm, {});
    size_t mi = 0;
    for( int l = 0; l<cfg.nl; l++ ) {
      const LayerCfg& L = cfg.L[l];
      for( int k = 0; k<K[l]; k++ )
        for( int n = 0; n<L.N; n++ )
          for( int g = 0; g<L.G; g++, mi++ ) q[mi].assign(L.a[n]*L.b[n], 0);
    }
    CodeWeights(rc, q, 1);
    for( int l = 0; l<cfg.nl; l++ ) {
      bias[l].clear();
      if( cfg.L[l].bias ) {
        bias[l].resize(cfg.L[l].outsz());
        for( auto& v : bias[l] ) v = int8_t(r.u8());
      }
    }
    return Finalize();
  }
};

// The trained model, frozen into integers (document G5): per layer one
// accumulator exponent e = min over terms of (input + weight exponents), each
// term shifted up by its excess g[k], the bias by g_b, and the sum shifted
// down by o = output exponent - e with rounding.  Terms with an all-zero mode
// are dropped.
static void Export(const Model& M, IntNet& I) {
  const NetCfg& c = M.cfg;
  I.cfg = c;
  I.q.clear();
  for( int l = 0; l<c.nl; l++ ) {
    const LayerCfg& L = c.L[l];
    const int gin = l ? (int)ceilf(M.w[M.off_ta[l-1]])-7 : 0;
    const int gout = l==c.nl-1 ? -LUNIT : (int)ceilf(M.w[M.off_ta[l]])-7;
    std::vector<int> ek;
    int kept = 0;
    for( int k = 0; k<L.K; k++ ) {
      std::vector<std::vector<int8_t>> mq;
      bool zero = false;
      int ex = gin;
      for( int n = 0; n<L.N; n++ ) {
        const int tw = M.Tw(l, k, n);
        const float s = M.WScale(tw);
        ex += (int)ceilf(M.w[tw])-M.qsh;
        bool any = false;
        for( int g = 0; g<L.G; g++ ) {
          const MatInfo& m = M.mats[M.Mat(l, k, n, g)];
          std::vector<int8_t> v(m.rows*m.cols);
          for( int j = 0; j<m.rows*m.cols; j++ ) {
            const float x = M.w[m.off+j];
            int mg = WMag(fabsf(x)/s, c.qmax);
            v[j] = int8_t(x<0 ? -mg : mg);
            any |= mg!=0;
          }
          mq.push_back(v);
        }
        zero |= !any;
      }
      if( zero ) continue;
      for( auto& v : mq ) I.q.push_back(v);
      ek.push_back(ex);
      kept++;
    }
    I.K[l] = kept;
    I.bias[l].clear();
    int eb = 1<<20;
    if( L.bias ) {
      const float sb = M.BScale(l);
      eb = (int)ceilf(M.w[M.off_tb[l]])-7;
      for( int e = 0; e<L.outsz(); e++ ) {
        float qv = floorf(M.w[M.off_b[l]+e]/sb+0.5f);
        qv = qv>ACT_MAX ? ACT_MAX : (qv<-ACT_MAX ? -ACT_MAX : qv);
        I.bias[l].push_back((int)qv);
      }
    }
    int e = eb;
    for( int x : ek ) e = std::min(e, x);
    if( e==(1<<20) ) e = gout;
    I.gk[l].resize(kept);
    for( int k = 0; k<kept; k++ ) I.gk[l][k] = ek[k]-e;
    I.gb[l] = L.bias ? eb-e : 0;
    I.o[l] = gout-e;
    I.mb[l] = 0;
  }
  // raise e where the accumulator bound would not fit int32
  for( int tries = 0; tries<64; tries++ ) {
    if( I.Finalize() ) return;
    bool moved = false;
    for( int l = 0; l<c.nl; l++ ) {
      // recompute this layer's bound after the generic Finalize failed
      double bnd = c.L[l].bias ? ldexp(double(ACT_MAX), I.gb[l]) : 0;
      double xmax = l ? ACT_MAX : 1;
      for( int k = 0; k<I.K[l]; k++ ) {
        double b = xmax;
        for( int n = 0; n<c.L[l].N; n++ ) {
          int rmax = 0;
          for( int g = 0; g<c.L[l].G; g++ ) {
            const auto& v = I.q[I.Mat(l, k, n, g)];
            int rows = c.L[l].b[n], cols = c.L[l].a[n];
            for( int r = 0; r<rows; r++ ) {
              int s = 0;
              for( int cc = 0; cc<cols; cc++ ) s += abs(v[r*cols+cc]);
              rmax = std::max(rmax, s);
            }
          }
          b *= rmax;
        }
        if( b>=16777216.0 ) die("term range exceeds 2^24 (matrices too large for this qmax)");
        bnd += ldexp(b, I.gk[l][k]);
      }
      if( bnd>=2147483647.0 ) {
        for( auto& g : I.gk[l] ) g--;
        I.gb[l]--;
        I.o[l]--;
        moved = true;
      }
    }
    if( !moved ) break;
  }
  if( !I.Finalize() ) die("internal: cannot freeze the network");
}
