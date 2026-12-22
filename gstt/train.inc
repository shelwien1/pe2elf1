// train.inc - context construction and training of one segment's network.

// What a position of a segment sees: the bytes before it back to its history
// start (the start of its run or of its parallel block, whichever is later),
// and its offset in its run as the position input (document G1-G3, G15).
struct SegCtx {
  const byte* d;
  uint n;
  int pbits;
  std::vector<uint> hs, pos;

  // runs: lengths of the runs making up the stream; chunks of csize bytes
  // are coded independently (each by its own range coder), so the history
  // also restarts at every chunk.  Reads no data: the decoder builds the
  // same boundaries before it has decoded anything.
  void Build(const byte* data, uint len, const std::vector<uint>& runs,
             uint csize, int pb) {
    d = data; n = len;
    hs.resize(n); pos.resize(n);
    uint rs = 0, ri = 0, rend = runs.empty() ? n : runs[0];
    uint maxrun = 0;
    for( uint r : runs ) maxrun = std::max(maxrun, r);
    pbits = pb>=0 ? pb : ilog2up(maxrun ? maxrun : 1);
    if( pbits>NIN/2 ) pbits = NIN/2;
    for( uint i = 0; i<n; i++ ) {
      while( i>=rend && ri+1<runs.size() ) { rs = rend; rend += runs[++ri]; }
      hs[i] = std::max(rs, i/csize*csize);
      pos[i] = i-rs;
    }
  }
};

// The 256 input bits of position i into lane `lane` of X (256 vectors):
// newest byte first, msb first; the position overwrites the oldest p bits.
// Bits are fed as -1/+1 (the alternative G1 suggests; 0/1 measured worse).
static INLINE void PutInput(const byte* d, uint i, uint hs, uint ps, int pbits,
                            float* X, int lane) {
  for( int j = 0; j<32; j++ ) {
    const long idx = long(i)-1-j;
    const uint h = idx>=long(hs) ? d[idx] : 0;
    float* x = X+(8*j)*LANES+lane;
    for( int b = 0; b<8; b++ ) x[b*LANES] = float(int((h>>(7-b))&1)*2-1);
  }
  for( int t = 0; t<pbits; t++ )
    X[(NIN-pbits+t)*LANES+lane] = float(int((ps>>(pbits-1-t))&1)*2-1);
}

struct TrainOpt {
  int epochs = 200, batch = 2048, verbose = 1, restarts = 3, quant = 7, ste = 0, clamp = 1;
  float lr0 = 0, lr1 = 0;       // 0: the document's Table 1 by terms per layer
  double penalty = 1.0;         // weight of the model-size term
  double warm = 0;              // share of the epochs with float weights
  int srel = 0;                 // weight steps in units of the matrix scale
  int ladder = 0;               // alternate terms start at 1/4 scale
  int inq = 0;                  // INQ stages after the float warm-up (0: off)
  int fit = 0;                  // scales fitted to the latents each step (no TQT)
  qword seed = 1;
};

// Table 1 learning rates, by terms per layer
static void DefaultLR(const NetCfg& c, float& lr0, float& lr1) {
  int K = c.L[0].K;
  if( K<=4 ) lr0 = 3e-2f, lr1 = 1e-5f;
  else if( K<=8 ) lr0 = 1e-2f, lr1 = 1e-5f;
  else lr0 = 5e-3f, lr1 = 1e-6f;
}

// Code lengths, in bits, of the weight magnitudes 0, 1, 2, 4 (signs included)
// under the static table their current histogram gives; the model-size
// penalty is the piecewise-linear interpolation of these (document G10).
static void WeightCosts(const Model& M, double* c) {
  double h[MAXQC];
  M.Histogram(h);
  double tot = 0;
  const int nm = QClasses(M.cfg.qmax);
  for( int i = 0; i<nm; i++ ) tot += h[i]+0.5;
  if( QLin(M.cfg.qmax) ) {
    // linear grids: zero from the histogram, magnitudes as a geometric
    // distribution of the same mean.  Costs from the raw class counts would
    // be jagged, and their gradient would herd the weights onto the levels
    // that happen to be common (measured: odd levels taking over).
    double nz = 0, sm = 0;
    for( int i = 1; i<nm; i++ ) { nz += h[i]; sm += h[i]*i; }
    const double p0 = (h[0]+0.5)/tot, mu = nz>0 ? std::max(1.0001, sm/nz) : 2.0;
    const double r = 1.0-1.0/mu;
    c[0] = -log2(p0);
    for( int i = 1; i<MAXQC; i++ ) c[i] = -log2(1-p0)-log2(1-r)-(i-1)*log2(r)+1.0;
    return;
  }
  for( int i = 0; i<nm; i++ ) c[i] = -log2((h[i]+0.5)/tot)+(i ? 1.0 : 0.0);
  for( int i = nm; i<MAXQC; i++ ) c[i] = c[nm-1];
}

static double ModelBitsEst(const Model& M, const double* c) {
  double h[MAXQC];
  M.Histogram(h);
  double bits = 0;
  for( int i = 0; i<MAXQC; i++ ) bits += h[i]*c[i];
  int nb = 0;
  for( int l = 0; l<M.cfg.nl; l++ ) nb += M.cfg.L[l].bias ? M.cfg.L[l].outsz() : 0;
  return bits+8.0*(48+4*M.cfg.nl+M.Terms()+nb);
}

struct Trainer {
  Model& M;
  const SegCtx& C;
  TrainOpt o;
  Pool& pool;
  std::vector<Tape> tapes;
  std::vector<float> m1, m2, G;
  std::vector<uint> perm;
  double cw[MAXQC];

  Trainer(Model& m, const SegCtx& c, const TrainOpt& opt, Pool& p)
    : M(m), C(c), o(opt), pool(p) {}

  // one batch of samples perm[base..base+nvec*16): forward, loss, backward
  double Batch(uint base, int nvec, float scale, int calib) {
    for( auto& T : tapes ) T.loss = 0;
    pool.Run(nvec, [&](int job, int t) {
      Tape& T = tapes[t];
      float* X = (float*)T.X(0);
      int tg[LANES];
      for( int j = 0; j<LANES; j++ ) {
        uint i = perm[base+job*LANES+j];
        PutInput(C.d, i, C.hs[i], C.pos[i], C.pbits, X, j);
        tg[j] = C.d[i];
      }
      Forward(M, T, calib);
      if( calib ) return;
      T.loss += LossGrad(M, T, tg, LANES, scale);
      Backward(M, T);
    });
    double loss = 0;
    for( auto& T : tapes ) loss += T.loss;
    return loss;
  }

  void Reduce() {
    const int np = M.np, nt = (int)tapes.size();
    const int chunk = 4096;
    pool.Run((np+chunk-1)/chunk, [&](int job, int) {
      int b = job*chunk, e = std::min(np, b+chunk);
      for( int i = b; i<e; i++ ) {
        float s = 0;
        for( int t = 0; t<nt; t++ ) { s += tapes[t].grad[i]; tapes[t].grad[i] = 0; }
        G[i] = s;
      }
    });
  }

  // gradient of (penalty/S) * model bits, added to G
  void Penalty() {
    if( o.penalty<=0 ) return;
    const double lam = o.penalty/C.n;
    const float ln2 = 0.69314718f;
    const int qm = M.cfg.qmax;
    // knots of the piecewise-linear cost: the magnitudes of the classes
    float kx[MAXQC];
    const int nk = QClasses(qm);
    for( int i = 0; i<MAXQC; i++ ) kx[i] = QKnot(i, qm);
    for( const auto& m : M.mats ) {
      const float s = M.sw[m.tw], is = 1.0f/s;
      double dT = 0;
      for( int j = 0; j<m.rows*m.cols; j++ ) {
        if( M.inq && M.frz[m.off+j] ) continue;
        const float x = M.w[m.off+j], u = fabsf(x)*is;
        float slope = 0;
        for( int i = 0; i<nk-1; i++ )
          if( u>=kx[i] && u<kx[i+1] ) { slope = float((cw[i+1]-cw[i])/(kx[i+1]-kx[i])); break; }
        if( QLin(qm) && nk>=2 && u>=kx[nk-1] )   // the geometric tail goes on
          slope = float((cw[nk-1]-cw[nk-2])/(kx[nk-1]-kx[nk-2]));
        if( slope==0 ) continue;
        G[m.off+j] += float(lam*slope*(x<0 ? -is : is));
        dT += -slope*u*ln2;
      }
      if( (M.quant&1) && !M.inq ) G[m.tw] += float(lam*dT);
    }
  }

  void Adam(qword t, float lr) {
    const float b1 = 0.9f, b2 = 0.999f, eps = 1e-8f;
    const float c1 = 1.0f-powf(b1, (float)t), c2 = 1.0f-powf(b2, (float)t);
    const float a = lr*sqrtf(c2)/c1;
    float* w = M.w.data();
    for( int i = 0; i<M.np; i++ ) {
      const float g = G[i];
      m1[i] = b1*m1[i]+(1-b1)*g;
      m2[i] = b2*m2[i]+(1-b2)*g*g;
      w[i] -= a*m1[i]/(sqrtf(m2[i])+eps*sqrtf(c2));
    }
    if( o.srel && (M.quant&1) ) {
      // undo and redo the weight steps scaled by s/2^-3, i.e. in units of
      // each matrix's quantization grid
      for( const auto& m : M.mats ) {
        const float f = M.sw[m.tw]*8.0f-1.0f;
        for( int j = 0; j<m.rows*m.cols; j++ ) {
          const int i = m.off+j;
          w[i] -= f*a*m1[i]/(sqrtf(m2[i])+eps*sqrtf(c2));
        }
      }
    }
  }

  // Float (fake-quantized) code length of the whole segment, in order, for
  // comparison with the integer path.
  double Eval() {
    M.Quantize();
    std::vector<uint> save;
    save.swap(perm);
    perm.resize((C.n+LANES-1)/LANES*LANES);
    for( uint i = 0; i<perm.size(); i++ ) perm[i] = std::min(i, C.n-1);
    const int nvec = (int)(perm.size()/LANES);
    for( auto& T : tapes ) T.loss = 0;
    pool.Run(nvec, [&](int job, int t) {
      Tape& T = tapes[t];
      float* X = (float*)T.X(0);
      int tg[LANES];
      const int nl = (int)std::min<uint>(LANES, C.n-job*LANES);
      for( int j = 0; j<LANES; j++ ) {
        uint i = perm[job*LANES+j];
        PutInput(C.d, i, C.hs[i], C.pos[i], C.pbits, X, j);
        tg[j] = C.d[i];
      }
      Forward(M, T, 0);
      T.loss += LossGrad(M, T, tg, nl, 0);
    });
    double loss = 0;
    for( auto& T : tapes ) loss += T.loss;
    perm.swap(save);
    return loss;
  }

  // TEMP: the float model's logits (bits) at every position, in order
  template<class Fn> void ForEachFloat(Fn fn) {
    M.Quantize();
    Tape& T = tapes[0];
    for( uint i0 = 0; i0<C.n; i0 += LANES ) {
      const int nl = (int)std::min<uint>(LANES, C.n-i0);
      float* X = (float*)T.X(0);
      memset(X, 0, sizeof(float)*NIN*LANES);
      for( int j = 0; j<nl; j++ ) PutInput(C.d, i0+j, C.hs[i0+j], C.pos[i0+j], C.pbits, X, j);
      Forward(M, T, 0);
      const v16f* z = T.X(M.cfg.nl);
      for( int j = 0; j<nl; j++ ) fn(i0+j, z, j);
    }
  }

  // Sets the activation thresholds to log2 of the largest value seen.
  void SetActRange() {
    for( int l = 0; l<M.cfg.nl-1; l++ ) {
      float mx = 1e-6f;
      for( auto& T : tapes ) mx = std::max(mx, T.amax[l]);
      M.w[M.off_ta[l]] = log2f(mx);
    }
  }

  // Returns the estimated total size in bits (data + model); the final
  // parameters stay in M.
  double Train(double o0_bits) {
    Rng rng(o.seed);
    if( o.lr0<=0 ) DefaultLR(M.cfg, o.lr0, o.lr1);
    tapes.resize(pool.n_threads);
    for( auto& T : tapes ) T.Init(M);
    G.assign(M.np, 0.0f);
    perm.resize(C.n);
    for( uint i = 0; i<C.n; i++ ) perm[i] = i;
    const int batch = std::max(LANES, o.batch/LANES*LANES);
    const uint steps_ep = C.n/batch ? C.n/batch : 1;
    const int bvec = C.n>=(uint)batch ? batch/LANES : int(C.n/LANES);
    if( bvec<1 ) return 1e30;
    std::vector<float> w0 = M.w;
    float lr0 = o.lr0, lr1 = o.lr1;
    double result = 1e30;
    for( int attempt = 0; attempt<=o.restarts; attempt++ ) {
      M.w = w0;
      m1.assign(M.np, 0.0f);
      m2.assign(M.np, 0.0f);
      // calibration: one unquantized batch sets the activation ranges
      for( uint i = C.n-1; i>0; i-- ) std::swap(perm[i], perm[rng.below(i+1)]);
      M.Quantize();
      for( auto& T : tapes ) for( int l = 0; l<MAXL; l++ ) T.amax[l] = 0;
      Batch(0, bvec, 0, 1);
      SetActRange();
      for( int l = 0; l<M.cfg.nl; l++ )
        if( M.cfg.L[l].bias && l<M.cfg.nl-1 ) M.w[M.off_tb[l]] = M.w[M.off_ta[l]];
      for( auto& T : tapes ) for( int l = 0; l<MAXL; l++ ) T.amax[l] = 0;
      M.Quantize();
      WeightCosts(M, cw);
      const qword total = qword(steps_ep)*o.epochs;
      qword step = 0;
      bool fail = false;
      double t0 = wall(), data_bits = 0;
      const int warm_ep = int(o.warm*o.epochs+0.5);
      const int qfull = M.quant;
      if( warm_ep>0 ) { M.quant = qfull&~1; M.Quantize(); }
      M.inq = 0;
      const int inq_len = o.inq>0 ? std::max(1, (o.epochs-warm_ep)/(o.inq+1)) : 0;
      for( int ep = 0; ep<o.epochs && !fail; ep++ ) {
        if( o.inq>0 && ep>=warm_ep ) {
          // INQ: stages freeze 1/2, 3/4, 7/8.. of each matrix, then a last
          // stage of plain QAT from the snapped latents
          const int st = (ep-warm_ep)/inq_len;
          if( (ep-warm_ep)%inq_len==0 && st<=o.inq ) {
            if( st==0 ) {
              M.quant = qfull;
              M.InitThresholds();
              M.inq = 1;
            }
            if( st<o.inq ) M.Freeze(1.0-ldexp(1.0, -(st+1)));
            else { M.SnapLatents(); M.inq = 0; }
            for( int i = 0; i<M.np; i++ ) m1[i] = m2[i] = 0;
            M.Quantize();
            WeightCosts(M, cw);
          }
        } else if( warm_ep>0 && ep==warm_ep ) {
          // float warm-up over: thresholds from the trained latents, then QAT
          M.quant = qfull;
          M.InitThresholds();
          for( int t = M.nw; t<M.nw+M.nt; t++ ) m1[t] = m2[t] = 0;
          M.Quantize();
          WeightCosts(M, cw);
        }
        for( uint i = C.n-1; i>0; i-- ) std::swap(perm[i], perm[rng.below(i+1)]);
        double loss = 0;
        for( uint s = 0; s<steps_ep; s++, step++ ) {
          const float lr = lr1+0.5f*(lr0-lr1)*(1.0f+cosf(3.14159265f*float(step)/float(total)));
          loss += Batch(s*bvec*LANES, bvec, 1.0f/(bvec*LANES), 0);
          if( step<20 ) SetActRange();
          Reduce();
          STEGrad(M, G.data());
          Penalty();
          Adam(step+1, lr);
          if( o.fit && (M.quant&1) && !M.inq ) M.FitThresholds();
          if( M.clamp && (M.quant&1) && !M.inq ) M.ClampLatents();
          M.Quantize();
        }
        data_bits = loss/(double(steps_ep)*bvec*LANES)*C.n;
        WeightCosts(M, cw);
        const double mb = ModelBitsEst(M, cw);
        if( o.verbose ) {
          double h[MAXQC], tot = 0;
          M.Histogram(h);
          for( int i = 0; i<MAXQC; i++ ) tot += h[i];
          fprintf(stderr, "\r  ep %3d/%d  data %.4f bpc  model %.0f B (%.0f%% zero)  total %.0f B  %.0fs   ",
                  ep+1, o.epochs, data_bits/C.n, mb/8, 100.0*h[0]/tot,
                  (data_bits+mb)/8, wall()-t0);
          if( o.verbose>1 ) {
            double tm = 0, tsd = 0, um = 0;
            for( int t = M.nw; t<M.nw+M.nt; t++ ) { tm += M.w[t]; tsd += M.w[t]*M.w[t]; }
            tm /= M.nt; tsd = sqrt(std::max(0.0, tsd/M.nt-tm*tm));
            for( const auto& m : M.mats ) for( int j = 0; j<m.rows*m.cols; j++ ) um += fabsf(M.w[m.off+j])/M.sw[m.tw];
            um /= M.nw;
            double clipped = 0;
            for( const auto& m : M.mats ) for( int j = 0; j<m.rows*m.cols; j++ ) clipped += !WInside(fabsf(M.w[m.off+j])/M.sw[m.tw], M.cfg.qmax);
            fprintf(stderr, " T %.2f+-%.2f  mean|w|/s %.3f  clipped %.1f%%  Tact", tm, tsd, um, 100*clipped/M.nw);
            for( int l = 0; l<M.cfg.nl-1; l++ ) fprintf(stderr, " %.2f", M.w[M.off_ta[l]]);
            fprintf(stderr, "\n");
          }
          fflush(stderr);
        }
        const bool last_try = attempt==o.restarts;
        if( !(loss==loss) || !(data_bits<1e300) ) fail = true;
        if( !last_try && ep==std::max(o.epochs/10, 2) && data_bits>=o0_bits ) fail = true;
      }
      if( o.verbose ) fprintf(stderr, "\n");
      if( !fail ) {
        const double ev = Eval();
        if( o.verbose ) fprintf(stderr, "  float model over the segment: %.4f bpc\n", ev/C.n);
        result = ev+ModelBitsEst(M, cw);
        break;
      }
      if( o.verbose )
        fprintf(stderr, "  no convergence, restarting with lr x0.3\n");
      lr0 *= 0.3f; lr1 *= 0.3f;
      o.lr0 = lr0; o.lr1 = lr1;
    }
    return result;
  }
};
