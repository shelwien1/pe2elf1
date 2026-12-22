// net.inc - the GSTT predictor: configuration, parameters, fake quantization
// and the float forward/backward pass used for training.
//
// A layer is  Y = sum_k  X x_1 M[k][1] x_2 M[k][2] ... x_N M[k][N]  (+ bias),
// then ReLU and int8 requantization, except after the last layer, whose
// output is the 256 logits in units of 2^-LUNIT bit.  The input of the first
// layer is the 256 context bits, reshaped row-major into the layer's input
// dims.  Order 2 with 16x16 matrices is the SBT layer  sum_k L_k*X*R_k^T.
// Each mode's fibers can be split into G groups with a matrix each (GSTT).
//
// Weights are fake-quantized in every forward pass to 0 or a signed power of
// two times a learned power-of-two scale, one scale per (term, mode); the
// activations to int8 with a learned power-of-two scale per layer.  The
// gradients go through straight-through estimators, and the thresholds get
// the TQT gradient (Jain et al.), as described in the document (4.4).

enum {
  NIN = 256,        // context bits
  NSYM = 256,       // output symbols
  MAXL = 16,        // layers
  MAXN = 8,         // tensor order
  LUNIT = 4,        // logits in units of 1/16 bit
  LOGIT_MAX = 2047, // logit clip, +-128 bits
  ACT_MAX = 127     // activation and bias clip
};

struct LayerCfg {
  int N, K, G, bias;
  int a[MAXN], b[MAXN];   // input and output dims per mode; matrix n is b x a
  int insz() const { int s = 1; for( int n = 0; n<N; n++ ) s *= a[n]; return s; }
  int outsz() const { int s = 1; for( int n = 0; n<N; n++ ) s *= b[n]; return s; }
};

struct NetCfg {
  int nl, qmax;
  LayerCfg L[MAXL];
};

static int log2i(int x) { int r = 0; while( (1<<r)<x ) r++; return r; }

// Parses an architecture: "LxK" then options separated by ':'
//   gG      G groups per mode                         (default 1)
//   dAxBx.. dims of every layer, product 256           (default 16x16)
//   hAxBx.. dims of the hidden activations (layers grow/shrink through
//           non-square matrices); same order as d
//   b       biases                                     (default none)
//   qQ      weight alphabet {0,+-1,..,+-Q}, Q in 1,2,4 (default 2)
// e.g. "5x8", "4x4:g4", "5x8:d4x8x8", "3x16:d16x16:h16x32".
static bool ParseArch(const char* s, NetCfg& c) {
  memset(&c, 0, sizeof(c));
  int nl = 0, K = 0, G = 1, bias = 0, qmax = 2;
  int nd = 2, d[MAXN] = {16, 16}, nh = 0, h[MAXN];
  if( sscanf(s, "%dx%d", &nl, &K)!=2 ) return false;
  const char* p = strchr(s, ':');
  while( p ) {
    p++;
    if( *p=='g' ) G = atoi(p+1);
    else if( *p=='b' ) bias = 1;
    else if( *p=='q' ) qmax = atoi(p+1);
    else if( *p=='d' || *p=='h' ) {
      int* t = *p=='d' ? d : h;
      int n = 0;
      const char* q = p+1;
      while( n<MAXN ) {
        t[n++] = atoi(q);
        while( *q>='0' && *q<='9' ) q++;
        if( *q!='x' ) break;
        q++;
      }
      if( *p=='d' ) nd = n; else nh = n;
    } else return false;
    p = strchr(p, ':');
  }
  if( nl<1 || nl>MAXL || K<1 || G<1 ) return false;
  if( qmax<1 || qmax>127 || (!(qmax&(qmax-1)) && qmax>64) ) return false;
  if( nh && nh!=nd ) return false;
  int prod = 1;
  for( int n = 0; n<nd; n++ ) prod *= d[n];
  if( prod!=NIN ) return false;
  c.nl = nl;
  c.qmax = qmax;
  for( int l = 0; l<nl; l++ ) {
    LayerCfg& L = c.L[l];
    L.N = nd; L.K = K; L.G = G; L.bias = bias;
    for( int n = 0; n<nd; n++ ) {
      L.a[n] = (l>0 && nh) ? h[n] : d[n];
      L.b[n] = (l<nl-1 && nh) ? h[n] : d[n];
    }
  }
  return true;
}

static std::string ArchName(const NetCfg& c) {
  char buf[256];
  const LayerCfg& L = c.L[0];
  int n = snprintf(buf, sizeof(buf), "%dx%d", c.nl, L.K);
  n += snprintf(buf+n, sizeof(buf)-n, ":d");
  for( int i = 0; i<L.N; i++ )
    n += snprintf(buf+n, sizeof(buf)-n, i ? "x%d" : "%d", L.a[i]);
  if( c.nl>1 && L.b[0]!=L.a[0] ) {
    n += snprintf(buf+n, sizeof(buf)-n, ":h");
    for( int i = 0; i<L.N; i++ )
      n += snprintf(buf+n, sizeof(buf)-n, i ? "x%d" : "%d", L.b[i]);
  }
  if( L.G>1 ) n += snprintf(buf+n, sizeof(buf)-n, ":g%d", L.G);
  if( L.bias ) n += snprintf(buf+n, sizeof(buf)-n, ":b");
  snprintf(buf+n, sizeof(buf)-n, ":q%d", c.qmax);
  return buf;
}

// ---------------------------------------------------------------------------
// Mode products: which fibers a mode-n product walks, as runs of evenly spaced
// fibers that share one group's matrix.
// ---------------------------------------------------------------------------
struct Run { int g, xb, yb, nf, sfx, sfy; };

struct ModePlan {
  int a, b, inner, in_size, out_size;
  std::vector<Run> runs;
};

// Mode n of layer c: the tensor going in has dims (b_0..b_{n-1}, a_n..a_{N-1}).
// Fiber (u,v) - u over the modes before n, v over the modes after - is in
// group (u*inner+v)*G/fibers, so groups are contiguous runs of fibers.
static bool MakePlan(ModePlan& P, const LayerCfg& c, int n) {
  int outer = 1, inner = 1;
  for( int m = 0; m<n; m++ ) outer *= c.b[m];
  for( int m = n+1; m<c.N; m++ ) inner *= c.a[m];
  const int a = c.a[n], b = c.b[n], F = outer*inner;
  P.a = a; P.b = b; P.inner = inner;
  P.in_size = outer*a*inner;
  P.out_size = outer*b*inner;
  P.runs.clear();
  if( F%c.G ) return false;
  const int fpg = F/c.G;
  for( int g = 0; g<c.G; g++ ) {
    int p0 = g*fpg, p1 = p0+fpg;
    if( inner==1 ) {
      P.runs.push_back({g, p0*a, p0*b, fpg, a, b});
    } else {
      for( int ph = p0; ph<p1; ) {
        int u = ph/inner, v = ph%inner;
        int len = std::min(inner-v, p1-ph);
        P.runs.push_back({g, u*a*inner+v, u*b*inner+v, len, 1, 1});
        ph += len;
      }
    }
  }
  return true;
}

static INLINE Fibers FibFwd(const ModePlan& P, const Run& r) {
  return Fibers{r.nf, P.inner, r.sfx, P.inner, r.sfy};
}
static INLINE Fibers FibBack(const ModePlan& P, const Run& r) {
  return Fibers{r.nf, P.inner, r.sfy, P.inner, r.sfx};
}

// ---------------------------------------------------------------------------
// Weight quantizer.  qmax a power of two (the document's grids): 0 or a
// signed power of two up to qmax, times s = 2^ceil(T)/qmax, thresholds as
// drawn in B FIG. 14 (half rounds up): |x|/s below 2^-1.5 is 0, below 2^0.5
// is 1, below 2^1.5 is 2, then 4, ..  Any other qmax (3, 7, .., 127): the
// integers 0..qmax times s = 2^(ceil(T)-7), rounded to nearest (extension:
// see README, "linear grids").
// ---------------------------------------------------------------------------
static INLINE bool QLin(int qmax) { return (qmax&(qmax-1))!=0; }
static INLINE int WMag(float u, int qmax) {
  if( QLin(qmax) ) { int q = (int)floorf(u+0.5f); return q>qmax ? qmax : q; }
  if( u<0.35355339f ) return 0;
  int v = 1;
  while( v<qmax && u>=v*1.41421356f ) v <<= 1;
  return v;
}
static INLINE float WClip(int qmax) { return QLin(qmax) ? qmax+0.5f : qmax*1.41421356f; }
enum { MAXQC = 16 };   // magnitude classes for the size estimate
// class of a magnitude, and the magnitude at a class's knot
static INLINE int QClass(int q, int qmax) {
  if( !q ) return 0;
  return std::min(MAXQC-1, QLin(qmax) ? q : log2i(q)+1);
}
static INLINE float QKnot(int c, int qmax) { return QLin(qmax) ? (float)c : (c ? ldexpf(1.0f, c-1) : 0.0f); }
static INLINE int QClasses(int qmax) { return std::min<int>(MAXQC, QLin(qmax) ? qmax+1 : log2i(qmax)+2); }
static INLINE bool WInside(float u, int qmax) { return u<WClip(qmax); }

struct MatInfo { int l, k, n, g, rows, cols, off, tw; };

// Layout of the parameter vector:
//   [matrices][weight thresholds T, one per (l,k,n)][biases][bias T][act T]
struct Model {
  NetCfg cfg;
  ModePlan plan[MAXL][MAXN];
  std::vector<MatInfo> mats;
  int mbase[MAXL], tbase[MAXL], off_b[MAXL], off_tb[MAXL], off_ta[MAXL];
  int nw, nt, np, lq, qsh, maxsz;
  std::vector<float> w;     // parameters

  // fake-quantized view, rebuilt by Quantize()
  int ste = 1;              // 0: no gradient past the clip, 1: identity everywhere
  int clamp = 0;            // clamp the latents to the clip point after each step
  int quant;                // bits: 1 weights, 2 activations/biases, 4 logit grid (7 = all, 0 = plain float)
  std::vector<float> wq, bq, sw;
  std::vector<SpMat<float>> sp, spT;
  float sa[MAXL], sb[MAXL];
  std::vector<byte> alpha;  // alphabet mask
  // incremental quantization (INQ): only the frozen weights are quantized,
  // the others train in float and make up for them
  int inq = 0;
  std::vector<byte> frz;

  int Mat(int l, int k, int n, int g) const {
    const LayerCfg& c = cfg.L[l];
    return mbase[l]+(k*c.N+n)*c.G+g;
  }
  int Tw(int l, int k, int n) const { return tbase[l]+k*cfg.L[l].N+n; }

  bool Build(const NetCfg& c) {
    cfg = c;
    lq = log2i(c.qmax);
    qsh = QLin(c.qmax) ? 7 : lq;
    mats.clear();
    int off = 0;
    maxsz = NIN;
    for( int l = 0; l<c.nl; l++ ) {
      const LayerCfg& L = c.L[l];
      if( l==0 && L.insz()!=NIN ) return false;
      if( l==c.nl-1 && L.outsz()!=NSYM ) return false;
      if( l>0 && L.insz()!=c.L[l-1].outsz() ) return false;
      for( int n = 0; n<L.N; n++ ) {
        if( !MakePlan(plan[l][n], L, n) ) return false;
        maxsz = std::max(maxsz, std::max(plan[l][n].in_size, plan[l][n].out_size));
      }
      mbase[l] = (int)mats.size();
      for( int k = 0; k<L.K; k++ )
        for( int n = 0; n<L.N; n++ )
          for( int g = 0; g<L.G; g++ ) {
            mats.push_back({l, k, n, g, L.b[n], L.a[n], off, 0});
            off += L.b[n]*L.a[n];
          }
    }
    nw = off;
    for( int l = 0; l<c.nl; l++ ) {
      tbase[l] = off;
      off += c.L[l].K*c.L[l].N;
    }
    nt = off-nw;
    for( auto& m : mats ) m.tw = Tw(m.l, m.k, m.n);
    for( int l = 0; l<c.nl; l++ ) {
      off_b[l] = off;
      off += c.L[l].bias ? c.L[l].outsz() : 0;
      off_tb[l] = off++;
      off_ta[l] = off++;
    }
    np = off;
    w.assign(np, 0.0f);
    wq.assign(nw, 0.0f);
    bq.assign(np, 0.0f);
    sw.assign(np, 1.0f);
    sp.resize(mats.size());
    spT.resize(mats.size());
    alpha.assign(NSYM, 1);
    quant = 7;
    return true;
  }

  // Kaiming-style init of the document: N(0, (2/K)^(1/N)/fan_in) with fan_in
  // the matrix's row count.  Thresholds: see below.
  void Init(qword seed, int ladder = 0) {
    Rng r(seed);
    for( auto& m : mats ) {
      const LayerCfg& L = cfg.L[m.l];
      double var = pow(2.0/L.K, 1.0/L.N)/m.rows;
      if( ladder ) {
        // terms alternate between full and 1/4 scale (split over the modes),
        // the total variance kept: (1 + 1/16)/2 per pair
        const double f = (m.k&1) ? 1.0/16 : 1.0;
        var *= pow(f/((1+1.0/16)/2), 1.0/L.N);
      }
      float sd = (float)sqrt(var);
      for( int i = 0; i<m.rows*m.cols; i++ )
        w[m.off+i] = sd*(float)r.normal();
    }
    InitThresholds();
    for( int l = 0; l<cfg.nl; l++ ) {
      w[off_ta[l]] = 0.0f;   // calibrated before training
      w[off_tb[l]] = l==cfg.nl-1 ? 4.0f : 0.0f;
    }
  }

  // Weight thresholds from the latent weights' spread, per (term, mode).
  void InitThresholds() {
    for( int l = 0; l<cfg.nl; l++ )
      for( int k = 0; k<cfg.L[l].K; k++ )
        for( int n = 0; n<cfg.L[l].N; n++ ) {
          double s2 = 0;
          int cnt = 0;
          for( int g = 0; g<cfg.L[l].G; g++ ) {
            const MatInfo& m = mats[Mat(l, k, n, g)];
            for( int i = 0; i<m.rows*m.cols; i++ ) s2 += w[m.off+i]*w[m.off+i];
            cnt += m.rows*m.cols;
          }
          // the scale nearest (in log2) to the MSE-optimal one for a
          // Gaussian: s/sigma = 1.143, 0.808, 0.503 for qmax 1, 2, 4;
          // ceil(T) then lands on it
          // (wider sets keep s = 0.5 sigma: the extra powers are for the tails)
          static const double copt[3] = {0.193, 0.693, 1.009};
          // linear grids: a step of sigma/2 (the weights grow into more levels)
          const double t = QLin(cfg.qmax) ? log2(0.5*sqrt(s2/cnt))+qsh
                                          : log2(sqrt(s2/cnt))+(lq<3 ? copt[lq] : lq-1+0.009);
          w[Tw(l, k, n)] = (float)(floor(t+0.5)-0.5);
        }
  }

  // Sets every threshold to the power-of-two scale with the least squared
  // quantization error of its matrices' current latents (exponent search
  // around the present one): the scale follows the weights as they grow.
  void FitThresholds() {
    for( int l = 0; l<cfg.nl; l++ )
      for( int k = 0; k<cfg.L[l].K; k++ )
        for( int n = 0; n<cfg.L[l].N; n++ ) {
          const int tw = Tw(l, k, n);
          const int e0 = (int)ceilf(w[tw]);
          double best = 1e300;
          int be = e0;
          for( int e = e0-2; e<=e0+2; e++ ) {
            const float s = ldexpf(1.0f, e-qsh);
            double err = 0;
            for( int g = 0; g<cfg.L[l].G; g++ ) {
              const MatInfo& m = mats[Mat(l, k, n, g)];
              for( int j = 0; j<m.rows*m.cols; j++ ) {
                const float x = fabsf(w[m.off+j]);
                const float d = x-(float)WMag(x/s, cfg.qmax)*s;
                err += d*d;
              }
            }
            if( err<best ) { best = err; be = e; }
          }
          w[tw] = be-0.5f;
        }
  }

  float WScale(int tw) const { return ldexpf(1.0f, (int)ceilf(w[tw])-qsh); }
  float AScale(int l) const { return ldexpf(1.0f, (int)ceilf(w[off_ta[l]])-7); }
  float BScale(int l) const { return ldexpf(1.0f, (int)ceilf(w[off_tb[l]])-7); }

  void Quantize() {
    for( int t = nw; t<nw+nt; t++ ) sw[t] = (quant&1) ? WScale(t) : 1.0f;
    for( size_t i = 0; i<mats.size(); i++ ) {
      const MatInfo& m = mats[i];
      const float s = sw[m.tw];
      for( int j = 0; j<m.rows*m.cols; j++ ) {
        const float x = w[m.off+j];
        if( !(quant&1) || (inq && !frz[m.off+j]) ) { wq[m.off+j] = x; continue; }
        const float mg = (float)WMag(fabsf(x)/s, cfg.qmax)*s;
        wq[m.off+j] = x<0 ? -mg : mg;
      }
      sp[i].Build(&wq[m.off], m.rows, m.cols, m.cols, 1);
      spT[i].Build(&wq[m.off], m.cols, m.rows, 1, m.cols);
    }
    for( int l = 0; l<cfg.nl; l++ ) {
      sa[l] = AScale(l);
      sb[l] = BScale(l);
      if( !cfg.L[l].bias ) continue;
      for( int e = 0; e<cfg.L[l].outsz(); e++ ) {
        const float x = w[off_b[l]+e];
        if( !(quant&2) ) { bq[off_b[l]+e] = x; continue; }
        float q = floorf(x/sb[l]+0.5f);
        q = q>ACT_MAX ? ACT_MAX : (q<-ACT_MAX ? -ACT_MAX : q);
        bq[off_b[l]+e] = q*sb[l];
      }
    }
  }

  // quantized weight symbols' histogram: counts[mag index][sign]
  void Histogram(double* h) const {   // h[0]=zero, h[1]=|1|, h[2]=|2|, h[3]=|4|, ..
    for( int i = 0; i<MAXQC; i++ ) h[i] = 0;
    for( const auto& m : mats ) {
      const float s = WScale(m.tw);
      for( int j = 0; j<m.rows*m.cols; j++ ) {
        h[QClass(WMag(fabsf(w[m.off+j])/s, cfg.qmax), cfg.qmax)] += 1;
      }
    }
  }
  // Freezes the largest-magnitude share `frac` of every matrix (INQ order).
  void Freeze(double frac) {
    frz.resize(nw, 0);
    std::vector<std::pair<float, int>> v;
    for( const auto& m : mats ) {
      const int sz = m.rows*m.cols, nf = int(frac*sz+0.5);
      v.clear();
      for( int j = 0; j<sz; j++ ) v.push_back({-fabsf(w[m.off+j]), j});
      std::sort(v.begin(), v.end());
      for( int i = 0; i<sz; i++ ) frz[m.off+v[i].second] = i<nf;
    }
  }
  // Latents onto their quantized values (the start of plain QAT).
  void SnapLatents() {
    for( const auto& m : mats ) {
      const float s = WScale(m.tw);
      for( int j = 0; j<m.rows*m.cols; j++ ) {
        float& x = w[m.off+j];
        const float mg = (float)WMag(fabsf(x)/s, cfg.qmax)*s;
        x = x<0 ? -mg : mg;
      }
    }
  }
  void ClampLatents() {
    const float c = WClip(cfg.qmax);
    for( const auto& m : mats ) {
      const float lim = c*WScale(m.tw);
      for( int j = 0; j<m.rows*m.cols; j++ ) {
        float& x = w[m.off+j];
        x = x>lim ? lim : (x<-lim ? -lim : x);
      }
    }
  }
  int Terms() const { int t = 0; for( int l = 0; l<cfg.nl; l++ ) t += cfg.L[l].K; return t; }
};

// ---------------------------------------------------------------------------
// One thread's buffers for a forward/backward pass over a vector of 16
// samples, and its gradient accumulator.
// ---------------------------------------------------------------------------
struct Tape {
  AVec<v16f> buf;
  int offX[MAXL+1], offA[MAXL];
  std::vector<int> offI;          // input of mode n>=1 of term k of layer l
  int iI[MAXL];                   // first offI index of layer l
  int offZ, offDZ, offDA, offD[2], offT[2];
  AVec<float> grad;               // np: dWq, dbq, ds_act at T_act
  double loss;
  float amax[MAXL];               // max pre-quantization activation seen

  void Init(const Model& M) {
    const NetCfg& c = M.cfg;
    int off = 0;
    offI.clear();
    for( int l = 0; l<c.nl; l++ ) {
      offX[l] = off; off += c.L[l].insz();
      offA[l] = off; off += c.L[l].outsz();
      iI[l] = (int)offI.size();
      for( int k = 0; k<c.L[l].K; k++ )
        for( int n = 1; n<c.L[l].N; n++ ) {
          offI.push_back(off);
          off += M.plan[l][n].in_size;
        }
    }
    offX[c.nl] = off; off += NSYM;      // logits (bits)
    offZ = offX[c.nl];
    offDZ = off; off += NSYM;
    offDA = off; off += M.maxsz;
    for( int i = 0; i<2; i++ ) { offD[i] = off; off += M.maxsz; }
    for( int i = 0; i<2; i++ ) { offT[i] = off; off += M.maxsz; }
    buf.resize(off);
    grad.resize(M.np);
    loss = 0;
    for( int l = 0; l<MAXL; l++ ) amax[l] = 0;
  }
  v16f* X(int l) { return buf.data()+offX[l]; }
  v16f* A(int l) { return buf.data()+offA[l]; }
  v16f* I(const Model& M, int l, int k, int n) {
    return buf.data()+offI[iI[l]+k*(M.cfg.L[l].N-1)+(n-1)];
  }
};

// Forward pass over the 16 samples whose input bits are in T.X(0).
// calib: no activation quantization (for the initial range calibration).
static void Forward(const Model& M, Tape& T, int calib) {
  const NetCfg& c = M.cfg;
  for( int l = 0; l<c.nl; l++ ) {
    const LayerCfg& L = c.L[l];
    const int osz = L.outsz();
    v16f* acc = T.A(l);
    memset((void*)acc, 0, osz*sizeof(v16f));
    for( int k = 0; k<L.K; k++ ) {
      const v16f* cur = T.X(l);
      for( int n = 0; n<L.N; n++ ) {
        const ModePlan& P = M.plan[l][n];
        const int last = n==L.N-1;
        v16f* dst = last ? acc : T.I(M, l, k, n+1);
        for( const Run& r : P.runs ) {
          const SpMat<float>& S = M.sp[M.Mat(l, k, n, r.g)];
          if( last ) ModeMul<1>(S, P.b, cur+r.xb, dst+r.yb, FibFwd(P, r));
          else       ModeMul<0>(S, P.b, cur+r.xb, dst+r.yb, FibFwd(P, r));
        }
        cur = dst;
      }
    }
    if( L.bias ) {
      const float* b = &M.bq[M.off_b[l]];
      for( int e = 0; e<osz; e++ ) acc[e] += vset(b[e]);
    }
    v16f* y = T.X(l+1);
    if( l==c.nl-1 ) {
      // logits in bits, rounded to the integer path's grid
      const float u = (float)(1<<LUNIT), iu = 1.0f/u;
      for( int e = 0; e<osz; e++ ) {
        v16f z = acc[e];
        if( M.quant&4 ) {
          for( int j = 0; j<LANES; j++ ) {
            float q = floorf(z[j]*u+0.5f);
            q = q>LOGIT_MAX ? LOGIT_MAX : (q<-LOGIT_MAX ? -LOGIT_MAX : q);
            z[j] = q*iu;
          }
        }
        y[e] = z;
      }
    } else {
      const float s = M.sa[l], is = 1.0f/s;
      v16f mx = {};
      for( int e = 0; e<osz; e++ ) {
        v16f a = acc[e]>0.0f ? acc[e] : vset(0.0f);
        mx = a>mx ? a : mx;
        if( calib || !(M.quant&2) ) { y[e] = a; continue; }
        v16f q = a*is+0.5f;
        for( int j = 0; j<LANES; j++ ) q[j] = floorf(q[j]);
        q = q>(float)ACT_MAX ? vset((float)ACT_MAX) : q;
        y[e] = q*s;
      }
      for( int j = 0; j<LANES; j++ ) T.amax[l] = std::max(T.amax[l], mx[j]);
    }
  }
}

// Softmax over the alphabet on the logits (bits): returns the summed loss in
// bits of the lanes whose target is given, and writes dL/dz*scale into DZ.
static double LossGrad(const Model& M, Tape& T, const int* tgt, int nlane, float scale) {
  const v16f* z = T.X(M.cfg.nl);
  v16f* dz = T.buf.data()+T.offDZ;
  v16f m = vset(-1e30f);
  for( int e = 0; e<NSYM; e++ )
    if( M.alpha[e] ) m = z[e]>m ? z[e] : m;
  v16f s = {};
  for( int e = 0; e<NSYM; e++ ) {
    if( !M.alpha[e] ) { dz[e] = vset(0.0f); continue; }
    dz[e] = vexp2(z[e]-m);
    s += dz[e];
  }
  const v16f is = 1.0f/s;
  double loss = 0;
  for( int e = 0; e<NSYM; e++ ) dz[e] *= is*scale;
  for( int j = 0; j<nlane; j++ ) {
    loss += log2(s[j])-(z[tgt[j]][j]-m[j]);
    dz[tgt[j]][j] -= scale;
  }
  for( int j = nlane; j<LANES; j++ )
    for( int e = 0; e<NSYM; e++ ) dz[e][j] = 0;
  return loss;
}

// Backward pass from DZ, accumulating into T.grad.
static void Backward(const Model& M, Tape& T) {
  const NetCfg& c = M.cfg;
  float* G = T.grad.data();
  const v16f* D = T.buf.data()+T.offDZ;   // dL/d(layer output)
  int dsel = 0;
  for( int l = c.nl-1; l>=0; l-- ) {
    const LayerCfg& L = c.L[l];
    const int osz = L.outsz();
    const v16f* acc = T.A(l);
    v16f* da = T.buf.data()+T.offDA;
    if( l==c.nl-1 ) {
      const float u = (float)(1<<LUNIT);
      for( int e = 0; e<osz; e++ ) {
        v16f d = D[e];
        if( M.quant&4 )
          for( int j = 0; j<LANES; j++ )
            if( fabsf(acc[e][j]*u)>=LOGIT_MAX+0.5f ) d[j] = 0;
        da[e] = d;
      }
    } else {
      const float s = M.sa[l], is = 1.0f/s;
      v16f ds = {};
      for( int e = 0; e<osz; e++ ) {
        v16f a = acc[e]>0.0f ? acc[e] : vset(0.0f);
        if( !(M.quant&2) ) { da[e] = acc[e]>0.0f ? D[e] : vset(0.0f); continue; }
        v16f u = a*is;
        v16f q = u+0.5f;
        for( int j = 0; j<LANES; j++ ) q[j] = floorf(q[j]);
        v16i in = u<(ACT_MAX+0.5f);
        q = q>(float)ACT_MAX ? vset((float)ACT_MAX) : q;
        da[e] = (in & (acc[e]>0.0f)) ? D[e] : vset(0.0f);
        ds += D[e]*(in ? q-u : q);
      }
      G[M.off_ta[l]] += hsum(ds);
    }
    if( L.bias ) {
      float* gb = G+M.off_b[l];
      for( int e = 0; e<osz; e++ ) gb[e] += hsum(da[e]);
    }
    v16f* dx = 0;
    if( l>0 ) {
      dx = T.buf.data()+T.offD[dsel];
      memset((void*)dx, 0, L.insz()*sizeof(v16f));
    }
    for( int k = 0; k<L.K; k++ ) {
      const v16f* dcur = da;
      int tsel = 0;
      for( int n = L.N-1; n>=0; n-- ) {
        const ModePlan& P = M.plan[l][n];
        const v16f* inp = n==0 ? T.X(l) : T.I(M, l, k, n);
        for( const Run& r : P.runs ) {
          const int mi = M.Mat(l, k, n, r.g);
          ModeGrad(G+M.mats[mi].off, P.b, P.a, inp+r.xb, dcur+r.yb, FibFwd(P, r));
        }
        if( n>0 ) {
          v16f* dst = T.buf.data()+T.offT[tsel];
          tsel ^= 1;
          for( const Run& r : P.runs )
            ModeMul<0>(M.spT[M.Mat(l, k, n, r.g)], P.a, dcur+r.yb, dst+r.xb, FibBack(P, r));
          dcur = dst;
        } else if( dx ) {
          for( const Run& r : P.runs )
            ModeMul<1>(M.spT[M.Mat(l, k, n, r.g)], P.a, dcur+r.yb, dx+r.xb, FibBack(P, r));
        }
      }
    }
    D = dx;
    dsel ^= 1;
  }
}

// Turns the summed gradients with respect to the fake-quantized values (in G)
// into gradients with respect to the latent parameters and the thresholds:
// STE for the values, TQT for log2 thresholds (dx~/ds = q - x/s inside the
// clipping range, q outside; ds/dT = s*ln2).
static void STEGrad(const Model& M, float* G) {
  const float ln2 = 0.69314718f;
  std::vector<double> dsw(M.np, 0.0);
  for( const auto& m : M.mats ) {
    const float s = M.sw[m.tw], is = 1.0f/s;
    double acc = 0;
    for( int j = 0; j<m.rows*m.cols; j++ ) {
      const float x = M.w[m.off+j], g = G[m.off+j];
      if( !(M.quant&1) ) continue;
      if( M.inq ) { if( M.frz[m.off+j] ) G[m.off+j] = 0; continue; }
      const float u = fabsf(x)*is;
      float q = (float)WMag(u, M.cfg.qmax);
      if( x<0 ) q = -q;
      if( WInside(u, M.cfg.qmax) ) acc += g*(q-x*is);
      else { acc += g*q; if( !M.ste ) G[m.off+j] = 0; }
    }
    dsw[m.tw] += acc;
  }
  for( int t = M.nw; t<M.nw+M.nt; t++ )
    G[t] = ((M.quant&1) && !M.inq) ? float(dsw[t]*M.sw[t]*ln2) : 0.0f;
  for( int l = 0; l<M.cfg.nl; l++ ) {
    const float sa = M.sa[l];
    G[M.off_ta[l]] = ((M.quant&2) && l<M.cfg.nl-1) ? G[M.off_ta[l]]*sa*ln2 : 0.0f;
    if( !M.cfg.L[l].bias || !(M.quant&2) ) { G[M.off_tb[l]] = 0; continue; }
    const float sb = M.sb[l], is = 1.0f/sb;
    double ds = 0;
    for( int e = 0; e<M.cfg.L[l].outsz(); e++ ) {
      float* g = &G[M.off_b[l]+e];
      const float u = M.w[M.off_b[l]+e]*is;
      float q = floorf(u+0.5f);
      if( fabsf(u)<ACT_MAX+0.5f ) ds += *g*(q-u);
      else { ds += *g*(q>0 ? ACT_MAX : -ACT_MAX); *g = 0; }
    }
    G[M.off_tb[l]] = float(ds*sb*ln2);
  }
}
