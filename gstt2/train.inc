// train.inc - the network's trainer (encoder only).
//
// The bank is run first; its stretched bit probabilities (st, one per coded
// bit) are the trainer's input, so the network learns only what the bank
// misses.  The weights are trained on their integer grid (rounding with
// straight-through gradients, a learned step per group of tensors) and the
// activations in float with the decoder's clamps: rounding the activations
// too trains worse (book1: 194.5K against 193.3K) than the small error the
// decoder's grids add to a float-trained network.  Truncated BPTT over T
// steps; a step takes 64 of the coding lanes (-g), 16 per vector.
//
// Loss = data bits + lam * model bits.  The model bits are the code length of
// every weight under a zero flag and a geometric magnitude per step group (a
// gate's input, state and bias parts; a matrix and its bias).
// Schedule (fractions of training): the bank's input fades in from x0 to xa;
// the quantizer starts at qf with the steps at qs*rms; the size penalty ramps
// from r0 to r1; the weights are averaged over the last 20%.
//
// Lane groups train on a team of threads that meets at spin barriers: one
// group per thread at a time, gradients summed in group order, then Adam by
// tensor.  The model does not depend on the thread count.

typedef float v16f __attribute__((vector_size(64)));
static INLINE v16f vs(float x) { return x-(v16f){}; }
static INLINE float hsum(v16f a) { float s = 0; for( int i = 0; i<16; i++ ) s += a[i]; return s; }
static INLINE v16f vmax(v16f a, v16f b) { return a>b ? a : b; }
static INLINE v16f vmin(v16f a, v16f b) { return a<b ? a : b; }
static INLINE v16f vround(v16f x) {           // to nearest, ties up: floor(x+0.5)
#if defined(__AVX512F__)
  return (v16f)_mm512_roundscale_ps((__m512)(x+0.5f), _MM_FROUND_TO_NEG_INF|_MM_FROUND_NO_EXC);
#else
  v16f r;
  for( int i = 0; i<16; i++ ) r[i] = floorf(x[i]+0.5f);
  return r;
#endif
}
// e^x, |x| < 80; relative error ~2e-7
static INLINE v16f vexp(v16f x) {
  x = vmin(vmax(x, vs(-80)), vs(80));
  const v16f k = vround(x*1.44269504f);
  const v16f r = x-k*0.693147181f;
  v16f p = vs(1/720.f);
  p = p*r+1/120.f; p = p*r+1/24.f; p = p*r+1/6.f; p = p*r+0.5f; p = p*r+1.f; p = p*r+1.f;
  typedef int32_t v16i __attribute__((vector_size(64)));
  const v16i e = (__builtin_convertvector(k, v16i)+127)<<23;
  return p*(v16f)e;
}
static INLINE v16f vsig(v16f x) { return 1.0f/(1.0f+vexp(-x)); }

struct NetOpt {
  int h = 64, e = 32, T = 32, epochs = 80, verbose = 0;
  int batch = 0;                 // lanes of a step, rounded up to 16 (0: 64)
  int wu = 200;                  // steps of the rate's warm-up
  float lr = 0.012f, wd = 0.05f, lam = 1, x0 = 0.15f, xa = 0.4f, qf = 0.4f, r0 = 0.4f, r1 = 0.6f, qs = 0.25f, ema = 0.998f;
  qword seed = 1;
  // a fine-tune from a trained network (a start): the bank's input and the
  // quantizer from the first step, the size penalty ramped in over the first
  // half (in full at once, a start from another file is pruned before it
  // adapts: book1 +1.05% instead of +0.19% at 20 epochs), a short warm-up.
  // The rate falls with the steps of an epoch (about the segment's bytes /
  // 2048) from 400 on: enwik8's first 3.9 MB (1,974 steps) gave 843,513 /
  // 842,103 / 840,833 / 841,019 / 841,990 bytes at 0.003 / 0.0045 / 0.006 /
  // 0.008 / 0.012, its next 2 MB (1,040) 439,046 at 0.008 and 439,163 at
  // 0.012; book1 (390) and wcc386 (325) lost 0.27% and 0.9% at 0.006
  void Tune(int ep, int steps) {
    x0 = xa = qf = r0 = 0; r1 = 0.5f; wu = 20; epochs = ep;
    if( steps>400 ) lr *= powf(400.0f/float(steps), 0.35f);
  }
};

// A trained network as the start of another segment's training: its latent
// weights over the full alphabet (E by byte, row 256 the lane's start; V and
// VB by the partial byte c0), whatever alphabet it was trained on.  has: the
// rows its segment had; a segment's other rows keep their initial values
struct NetStart {
  int h = 0, e = 0, cls = -1;    // the shape; the class of the segment it came from
  std::string from;              // where it came from (-v)
  bool given = false;            // built in or from a file (-w): a network trained from it counts as trained in full (-N)
  std::vector<float> w[NT_N];
  std::vector<byte> has[2];      // E's 257 rows, V's 256
  bool Empty() const { return !h; }
  static int Rows(int k, int r) { return k==NT_E ? 257 : k==NT_V || k==NT_VB ? 256 : r; }
  std::vector<byte> Bytes() const {
    Wr o;
    o.put(std::vector<byte>{'G', 'S', 'N', '1'});
    o.var(qword(h)); o.var(qword(e)); o.var(qword(cls+1));
    for( auto& m : has ) o.put(m);
    for( auto& t : w ) for( float x : t ) { uint u; memcpy(&u, &x, 4); for( int j = 0; j<4; j++ ) o.u8(byte(u>>(8*j))); }
    return o.b;
  }
  // false: not a start of this format
  bool FromBytes(const std::vector<byte>& b) {
    *this = NetStart();
    if( b.size()<8 || memcmp(b.data(), "GSN1", 4) ) return false;
    Rd r(b.data()+4, b.data()+b.size());
    const qword hh = r.var(), ee = r.var(), cc = r.var();
    if( hh<16 || hh>NET_MAXH || hh%16 || ee<16 || ee>NET_MAXE || ee%16 || cc>3 ) return false;
    NetShape s;
    s.h = int(hh); s.e = int(ee); s.A = 256; s.nn = 256;
    has[0].resize(257); has[1].resize(256);
    for( auto& m : has ) { if( size_t(r.e-r.p)<m.size() ) return false; memcpy(m.data(), r.take(m.size()), m.size()); }
    for( int k = 0; k<NT_N; k++ ) {
      int rr, c;
      s.Dims(k, rr, c);
      w[k].resize(size_t(Rows(k, rr))*c);
      if( size_t(r.e-r.p)<w[k].size()*4 ) return false;
      const byte* p = r.take(w[k].size()*4);
      for( size_t i = 0; i<w[k].size(); i++ ) { const uint u = uint(p[4*i])|uint(p[4*i+1])<<8|uint(p[4*i+2])<<16|uint(p[4*i+3])<<24; memcpy(&w[k][i], &u, 4); }
    }
    if( r.p!=r.e ) return false;
    h = int(hh); e = int(ee); cls = int(cc)-1;
    return true;
  }
};

// tensors that share one step and one code-length model: a gate's three
// parts, a matrix and its bias
static const int kStepGrp[][4] = {{NT_E, -1}, {NT_ZX, NT_ZH, NT_ZB, -1}, {NT_RX, NT_RH, NT_RB, -1},
                                  {NT_CX, NT_CH, NT_CB, -1}, {NT_O, -1}, {NT_V, NT_VB, -1}, {NT_G, NT_GB, -1}};
enum { NT_GRPS = 7 };

struct NetTrainer {
  struct Ten {
    int r = 0, c = 0;
    std::vector<float> w, q, m, v, avg, wt;   // latent, quantized, Adam, average; q transposed (the backward pass's matrices)
    std::vector<std::vector<float>> g;        // per group
    float ls = 0, lm = 0, lv = 0;             // log2 step and its Adam state
  };
  NetShape sh;
  NetOpt o;
  Tree tree;
  const byte* d = 0;
  const word* rec = 0;                        // the bank pass's record
  const short* st = 0;                        // its stretched probabilities (St), while needed
  std::vector<short> stv;
  uint n = 0, cs = 0;
  int nl = 0, ng = 0, nw = 0;
  int nb = 0, ns = 0;                         // lane groups of a step, steps of a window
  Ten P[NT_N];
  bool qon = false;
  float alpha = 0, lamt = 0;
  Pool& pool;
  double train_s = 0, mbytes = 0, dbytes = 0;
  bool on_device = false;                     // the last Train ran on the OpenCL device
  double give_up = 0;                         // stop when model + data stays above this (bytes; 0: never)
  bool gave_up = false;
  long wins = 0;                              // windows trained by the last training loop
  double dev_eval[2] = {-1, -1};              // the device's data bytes of the last weights and their average (-1: none)
  std::string* log = 0;                       // -v's lines go here (0: to stderr)

  struct Grp {                                // a group's state between windows
    std::vector<v16f> h;                      // the hidden state where the last window ended
    double loss = 0;
  };
  std::vector<Grp> G;
  // a window's activations, the backward pass's input: a thread's own,
  // whichever group and trainer it works on (1.7 MB for h64 e32 T32; as a
  // group's, 140 MB for a segment of 1312 lanes, a step's groups
  // elsewhere in memory each step)
  struct Act {
    std::vector<v16f> x, h, z, r, rh, c, y, mz, mr, mc, my, mg, dy, dg, dz, dr, dc;
    std::vector<int> sym;
  };
  Act& Acts() const {
    static thread_local Act a;
    const size_t T = size_t(o.T), h = size_t(o.h), e = size_t(o.e);
    if( a.z.size()<T*h || a.x.size()<T*e || a.mg.size()<T ) {
      for( auto* v : {&a.z, &a.r, &a.rh, &a.c, &a.mz, &a.mr, &a.mc, &a.dz, &a.dr, &a.dc} ) v->resize(std::max(v->size(), T*h));
      a.h.resize(std::max(a.h.size(), (T+1)*h));
      for( auto* v : {&a.x, &a.y, &a.my, &a.dy} ) v->resize(std::max(v->size(), T*e));
      a.mg.resize(std::max(a.mg.size(), T)); a.dg.resize(std::max(a.dg.size(), T));
      a.sym.resize(std::max(a.sym.size(), T*16));
    }
    return a;
  }

  explicit NetTrainer(Pool& p) : pool(p) {}
  void Say(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if( !log ) g_prog.Say(fmt, ap);
    else { char b[512]; vsnprintf(b, sizeof(b), fmt, ap); *log += b; }
    va_end(ap);
  }
  // st from the record, or freed
  void St(bool on) {
    if( on && !st ) { stv.resize(size_t(n)*8); for( size_t k = 0; k<stv.size(); k++ ) stv[k] = Tb().st[rec[k]>>4]; st = stv.data(); }
    if( !on ) { std::vector<short>().swap(stv); st = 0; }
  }
  // the host's buffers, for its training and the evaluation: the groups'
  // states, and (train) the gradients of a step's groups (group gi's in
  // gi % nb: a step's are g0 to g0+nb-1, g0 a multiple of nb)
  void Host(bool train) {
    if( G.empty() ) {
      G.resize(ng);
      for( auto& g : G ) g.h.assign(size_t(o.h), vs(0));
    }
    if( train && P[0].g.empty() ) for( auto& t : P ) t.g.assign(nb, std::vector<float>(t.w.size(), 0));
  }
  void Release() {
    std::vector<Grp>().swap(G);
    for( auto& t : P ) std::vector<std::vector<float>>().swap(t.g);
    St(false);
  }
  // the matrices the backward pass multiplies by from the other side
  static bool Transposed(int k) { return (k>=NT_ZX && k<=NT_CH) || k==NT_O; }
  // the canonical row of each of the segment's rows: E's by byte (256: the
  // lane's start), V's and VB's by the partial byte; -1: none
  void CanonRows(int k, std::vector<int>& at) const {
    at.assign(NetStart::Rows(k, P[k].r), -1);
    if( k==NT_E ) {
      for( int b = 0; b<256; b++ ) if( (b<255 ? tree.sym[b+1] : tree.A)!=tree.sym[b] ) at[b] = tree.sym[b];
      at[256] = tree.A;
    } else if( k==NT_V || k==NT_VB ) {
      for( int c0 = 1; c0<256; c0++ ) at[c0] = tree.id[c0];
    } else for( int r = 0; r<P[k].r; r++ ) at[r] = r;
  }
  // the latent weights as a start for other segments
  void Save(NetStart& s) const {
    s = NetStart();
    s.h = o.h; s.e = o.e;
    s.has[0].assign(257, 0); s.has[1].assign(256, 0);
    std::vector<int> at;
    for( int k = 0; k<NT_N; k++ ) {
      const Ten& t = P[k];
      CanonRows(k, at);
      s.w[k].assign(at.size()*t.c, 0.f);
      for( size_t r = 0; r<at.size(); r++ ) if( at[r]>=0 ) {
        memcpy(&s.w[k][r*t.c], &t.w[size_t(at[r])*t.c], t.c*sizeof(float));
        if( k==NT_E ) s.has[0][r] = 1;
        if( k==NT_V ) s.has[1][r] = 1;
      }
    }
  }
  // starts from s (of the same shape), after Setup
  void Load(const NetStart& s) {
    std::vector<int> at;
    for( int k = 0; k<NT_N; k++ ) {
      Ten& t = P[k];
      CanonRows(k, at);
      const std::vector<byte>* m = k==NT_E ? &s.has[0] : k==NT_V || k==NT_VB ? &s.has[1] : 0;
      for( size_t r = 0; r<at.size(); r++ ) if( at[r]>=0 && (!m || (*m)[r]) )
        memcpy(&t.w[size_t(at[r])*t.c], &s.w[k][r*t.c], t.c*sizeof(float));
    }
  }
  // the bytes of a lane, 0 past the last one (no uint overflow for any n)
  uint Len(uint lane) const { return lane<uint(nl) ? std::min(cs, n-lane*cs) : 0; }

  void Setup(const NetOpt& opt, const byte* data, uint nn, uint csize, const word* record, const Tree& tr) {
    o = opt; d = data; n = nn; cs = csize; rec = record;
    tree = tr;
    sh.A = tree.A; sh.e = o.e; sh.h = o.h; sh.nn = tree.nn;
    nl = int(NChunks(n, cs));
    ng = (nl+15)/16;
    nw = int((cs+o.T-1)/o.T);
    // 64 lanes a step by default: 256 at once train worse (book1: +2.4 KB)
    nb = std::max(1, std::min(ng, o.batch ? (o.batch+15)/16 : 4));
    ns = (ng+nb-1)/nb;
    Rng R(o.seed);
    for( int k = 0; k<NT_N; k++ ) {
      Ten& t = P[k];
      sh.Dims(k, t.r, t.c);
      const size_t N = size_t(t.r)*t.c;
      t.w.assign(N, 0); t.m.assign(N, 0); t.v.assign(N, 0); t.q.assign(N, 0);
      if( Transposed(k) ) t.wt.assign(N, 0);
      float sd = 0;
      switch( k ) {
        case NT_E: sd = 0.5f; break;
        case NT_ZX: case NT_RX: case NT_CX: sd = 1/sqrtf(float(o.e)); break;
        case NT_ZH: case NT_RH: case NT_CH: case NT_O: sd = 1/sqrtf(float(o.h)); break;
        case NT_V: sd = 0.02f; break;
        default: break;
      }
      for( auto& x : t.w ) x = float(R.normal()*sd);
      if( k==NT_ZB ) for( auto& x : t.w ) x = -1;
    }
  }

  // ---- products over 16-lane vectors ----
  // These two take most of the host's training.  Their multiply-adds are
  // fused (the host's model need not match the device's, nor run the same
  // operations as the program elsewhere, built with -ffp-contract=off): a
  // 64 x 64 MV for 16 lanes took 1.47 us on Ice Lake with AVX-512 and 0.85
  // fused, 2.03 and 1.54 with AVX2 (4 rows a pass: 8 spill there); OG 1.35
  // and 1.17 times as fast.  Each sum runs in the same order as unfused, so
  // AVX2 and AVX-512 builds give the same model.  (ISPC compiled MV to the
  // same speed as these: 1.47 us unfused, 0.94 fused.)
#if defined(__AVX512F__)
  enum { MV_ROWS = 8 };
#else
  enum { MV_ROWS = 4 };
#endif
  // out[i] (+)= sum_j W[i][j] in[j]
  static void MV(const float* W, int R, int C, const v16f* in, v16f* out, bool acc) {
#pragma clang fp contract(fast)
    int i = 0;
    for( ; i+MV_ROWS<=R; i += MV_ROWS ) {
      v16f a[MV_ROWS];
      for( int k = 0; k<MV_ROWS; k++ ) a[k] = acc ? out[i+k] : vs(0);
      const float* w = W+size_t(i)*C;
      for( int j = 0; j<C; j++ ) {
        const v16f x = in[j];
        for( int k = 0; k<MV_ROWS; k++ ) a[k] += x*w[size_t(k)*C+j];
      }
      for( int k = 0; k<MV_ROWS; k++ ) out[i+k] = a[k];
    }
    for( ; i<R; i++ ) {
      v16f a = acc ? out[i] : vs(0);
      for( int j = 0; j<C; j++ ) a += in[j]*W[size_t(i)*C+j];
      out[i] = a;
    }
  }
  // Gr[i][j] += sum_t sum_lanes a[t][i] b[t][j]
  static void OG(float* Gr, int R, int C, const v16f* a, int as, const v16f* b, int bs, int T) {
#pragma clang fp contract(fast)
    for( int i = 0; i<R; i += 4 ) for( int j = 0; j<C; j += 4 ) {
      const int ri = std::min(4, R-i), cj = std::min(4, C-j);
      v16f s[4][4] = {};
      for( int t = 0; t<T; t++ ) {
        const v16f* A = a+size_t(t)*as+i;
        const v16f* B = b+size_t(t)*bs+j;
        if( ri==4 && cj==4 ) { for( int p = 0; p<4; p++ ) for( int q = 0; q<4; q++ ) s[p][q] += A[p]*B[q]; }
        else for( int p = 0; p<ri; p++ ) for( int q = 0; q<cj; q++ ) s[p][q] += A[p]*B[q];
      }
      for( int p = 0; p<ri; p++ ) for( int q = 0; q<cj; q++ ) Gr[size_t(i+p)*C+j+q] += hsum(s[p][q]);
    }
  }

  // forward (and with train, backward) of group gi over window w
  void Window(int gi, int w, bool train) {
    Grp& gs = G[gi];
    Act& q = Acts();
    const int h = o.h, e = o.e, gk = gi%nb;
    const uint t0 = uint(w)*o.T;
    const int TT = int(std::min<uint>(o.T, cs-t0));
    if( train ) for( int k = 0; k<NT_N; k++ ) std::fill(P[k].g[gk].begin(), P[k].g[gk].end(), 0.f);
    for( int i = 0; i<h; i++ ) q.h[i] = w ? gs.h[i] : vs(0);       // where the last window ended
    const float* E = P[NT_E].q.data();
    const float* V = P[NT_V].q.data();
    const float* VB = P[NT_VB].q.data();
    const float* Gv = P[NT_G].q.data();
    const float gb = P[NT_GB].q[0];
    double ls = 0;
    ALIGN(64) float xb[NET_MAXE*16], yl[16*NET_MAXE], dyl[16*NET_MAXE];
    v16f az[NET_MAXH], ar[NET_MAXH], ac[NET_MAXH];
    for( int t = 0; t<TT; t++ ) {
      v16f* x = &q.x[size_t(t)*e];
      v16f* hp = &q.h[size_t(t)*h];
      v16f* hn = &q.h[size_t(t+1)*h];
      for( int l = 0; l<16; l++ ) {
        const uint lane = uint(gi*16+l), i = lane*cs+t0+t;
        const int s = t0+t>=Len(lane) || t0+t==0 ? sh.A : tree.sym[d[i-1]];
        q.sym[t*16+l] = s;
        for( int k = 0; k<e; k++ ) xb[k*16+l] = E[size_t(s)*e+k];
      }
      for( int k = 0; k<e; k++ ) memcpy(&x[k], xb+k*16, 64);
      MV(P[NT_ZX].q.data(), h, e, x, az, false); MV(P[NT_ZH].q.data(), h, h, hp, az, true);
      MV(P[NT_RX].q.data(), h, e, x, ar, false); MV(P[NT_RH].q.data(), h, h, hp, ar, true);
      v16f* z = &q.z[size_t(t)*h]; v16f* r = &q.r[size_t(t)*h]; v16f* rh = &q.rh[size_t(t)*h]; v16f* c = &q.c[size_t(t)*h];
      v16f* mz = &q.mz[size_t(t)*h]; v16f* mr = &q.mr[size_t(t)*h]; v16f* mc = &q.mc[size_t(t)*h];
      const float* ZB = P[NT_ZB].q.data(); const float* RB = P[NT_RB].q.data(); const float* CB = P[NT_CB].q.data();
      for( int i = 0; i<h; i++ ) {
        v16f a = az[i]+ZB[i];
        mz[i] = a>-8.0f && a<8.0f ? vs(1) : vs(0);
        z[i] = vsig(vmin(vmax(a, vs(-8)), vs(8)));
        a = ar[i]+RB[i];
        mr[i] = a>-8.0f && a<8.0f ? vs(1) : vs(0);
        r[i] = vsig(vmin(vmax(a, vs(-8)), vs(8)));
        rh[i] = r[i]*hp[i];
      }
      MV(P[NT_CX].q.data(), h, e, x, ac, false); MV(P[NT_CH].q.data(), h, h, rh, ac, true);
      for( int i = 0; i<h; i++ ) {
        const v16f a = ac[i]+CB[i];
        mc[i] = a>-8.0f && a<8.0f ? vs(1) : vs(0);
        c[i] = 2.0f*vsig(2.0f*vmin(vmax(a, vs(-8)), vs(8)))-1.0f;
        hn[i] = (1.0f-z[i])*hp[i]+z[i]*c[i];
      }
      v16f* y = &q.y[size_t(t)*e];
      v16f* my = &q.my[size_t(t)*e];
      MV(P[NT_O].q.data(), e, h, hn, y, false);
      for( int k = 0; k<e; k++ ) {
        my[k] = y[k]>-8.0f && y[k]<8.0f ? vs(1) : vs(0);
        y[k] = vmin(vmax(y[k], vs(-8)), vs(8));
      }
      v16f ga = vs(gb);
      for( int k = 0; k<h; k++ ) ga += hn[k]*Gv[k];
      // the gate's gradient: 1 inside its range, and at a clamp (2: above,
      // -2: below) only what leads back in.  While the bank fades in, more
      // of it helps and the gate runs to the top; with no way back it held
      // the bank at 5 times once it was in full
      q.mg[t] = ga>-1.0f && ga<4.0f ? vs(1) : ga>=4.0f ? vs(2) : vs(-2);
      ga = vmin(vmax(ga, vs(-1)), vs(4));
      ALIGN(64) float gl[16], dgl[16] = {};
      memcpy(gl, &ga, 64);
      for( int k = 0; k<e; k++ ) memcpy(xb+k*16, &y[k], 64);
      for( int l = 0; l<16; l++ ) for( int k = 0; k<e; k++ ) yl[l*e+k] = xb[k*16+l];
      memset(dyl, 0, sizeof(float)*16*e);
      float* gV = train ? P[NT_V].g[gk].data() : 0;
      float* gVB = train ? P[NT_VB].g[gk].data() : 0;
      for( int l = 0; l<16; l++ ) {
        const uint lane = uint(gi*16+l), i = lane*cs+t0+t;
        if( t0+t>=Len(lane) ) continue;
        const int sy = d[i];
        const float* Y = yl+l*e;
        float* D = dyl+l*e;
        for( int b = 0, c0 = 1; b<8; b++ ) {
          const int bit = (sy>>(7-b))&1, nd = tree.id[c0];
          c0 = c0*2+bit;
          if( nd<0 ) continue;
          const float* vv = V+size_t(nd)*e;
          float zn = VB[nd];
          for( int k = 0; k<e; k++ ) zn += vv[k]*Y[k];
          const float sb = Tb().st[rec[size_t(i)*8+b]>>4]*(1/256.f)*alpha;
          float xf = sb*(1+gl[l])+zn;
          xf = std::min(12.f, std::max(-12.f, xf));
          const float p = 1/(1+expf(-xf));
          ls -= log2f(bit ? p : 1-p);
          if( train ) {
            const float er = p-bit;
            float* gv = gV+size_t(nd)*e;
            gVB[nd] += er;
            for( int k = 0; k<e; k++ ) { gv[k] += er*Y[k]; D[k] += er*vv[k]; }
            dgl[l] += er*sb;
          }
        }
      }
      if( train ) {
        for( int l = 0; l<16; l++ ) for( int k = 0; k<e; k++ ) xb[k*16+l] = dyl[l*e+k];
        for( int k = 0; k<e; k++ ) { v16f dv; memcpy(&dv, xb+k*16, 64); q.dy[size_t(t)*e+k] = dv*my[k]; }
        v16f dg;
        memcpy(&dg, dgl, 64);
        const v16f mg = q.mg[t];
        q.dg[t] = mg==1.0f || mg*dg>0.0f ? dg : vs(0);
      }
    }
    for( int i = 0; i<h; i++ ) gs.h[i] = q.h[size_t(TT)*h+i];     // (a window not the last is T long)
    gs.loss += ls;
    if( !train ) return;
    // backward through the window
    v16f dh[NET_MAXH], dhn[NET_MAXH], drh[NET_MAXH], dx[NET_MAXE];
    for( int i = 0; i<h; i++ ) dhn[i] = vs(0);
    const float* OT = P[NT_O].wt.data();
    float* gE = P[NT_E].g[gk].data();
    for( int t = TT-1; t>=0; t-- ) {
      const v16f* z = &q.z[size_t(t)*h]; const v16f* r = &q.r[size_t(t)*h]; const v16f* c = &q.c[size_t(t)*h];
      const v16f* hp = &q.h[size_t(t)*h];
      v16f* dz = &q.dz[size_t(t)*h]; v16f* dr = &q.dr[size_t(t)*h]; v16f* dc = &q.dc[size_t(t)*h];
      MV(OT, h, e, &q.dy[size_t(t)*e], dhn, true);
      for( int k = 0; k<h; k++ ) dhn[k] += q.dg[t]*Gv[k];
      for( int k = 0; k<h; k++ ) {
        const v16f g = dhn[k];
        dz[k] = g*(c[k]-hp[k])*z[k]*(1.0f-z[k])*q.mz[size_t(t)*h+k];
        dc[k] = g*z[k]*(1.0f-c[k]*c[k])*q.mc[size_t(t)*h+k];
        dh[k] = g*(1.0f-z[k]);
      }
      MV(P[NT_CH].wt.data(), h, h, dc, drh, false);
      for( int k = 0; k<h; k++ ) {
        dr[k] = drh[k]*hp[k]*r[k]*(1.0f-r[k])*q.mr[size_t(t)*h+k];
        dh[k] += drh[k]*r[k];
      }
      MV(P[NT_ZH].wt.data(), h, h, dz, dh, true);
      MV(P[NT_RH].wt.data(), h, h, dr, dh, true);
      MV(P[NT_ZX].wt.data(), e, h, dz, dx, false);
      MV(P[NT_RX].wt.data(), e, h, dr, dx, true);
      MV(P[NT_CX].wt.data(), e, h, dc, dx, true);
      for( int k = 0; k<e; k++ ) memcpy(xb+k*16, &dx[k], 64);
      for( int l = 0; l<16; l++ ) { float* ge = gE+size_t(q.sym[t*16+l])*e; for( int k = 0; k<e; k++ ) ge[k] += xb[k*16+l]; }
      for( int k = 0; k<h; k++ ) dhn[k] = dh[k];
    }
    OG(P[NT_ZX].g[gk].data(), h, e, q.dz.data(), h, q.x.data(), e, TT);
    OG(P[NT_RX].g[gk].data(), h, e, q.dr.data(), h, q.x.data(), e, TT);
    OG(P[NT_CX].g[gk].data(), h, e, q.dc.data(), h, q.x.data(), e, TT);
    OG(P[NT_ZH].g[gk].data(), h, h, q.dz.data(), h, q.h.data(), h, TT);
    OG(P[NT_RH].g[gk].data(), h, h, q.dr.data(), h, q.h.data(), h, TT);
    OG(P[NT_CH].g[gk].data(), h, h, q.dc.data(), h, q.rh.data(), h, TT);
    OG(P[NT_O].g[gk].data(), e, h, q.dy.data(), e, &q.h[h], h, TT);
    OG(P[NT_G].g[gk].data(), 1, h, q.dg.data(), 1, &q.h[h], h, TT);
    float* gZB = P[NT_ZB].g[gk].data(); float* gRB = P[NT_RB].g[gk].data(); float* gCB = P[NT_CB].g[gk].data();
    float sgb = 0;
    for( int t = 0; t<TT; t++ ) {
      for( int k = 0; k<h; k++ ) { gZB[k] += hsum(q.dz[size_t(t)*h+k]); gRB[k] += hsum(q.dr[size_t(t)*h+k]); gCB[k] += hsum(q.dc[size_t(t)*h+k]); }
      sgb += hsum(q.dg[t]);
    }
    P[NT_GB].g[gk][0] += sgb;
  }

  // the code length of tensor k under the zero flag + geometric model, bits;
  // with grad, the rate gradient (per unit of lamt/nw) goes to gr and the
  // step's to gs
  double ModelBits(int gr_, float* const* gr = 0, double* gs = 0, float scale = 0) const {
    const int* mem = kStepGrp[gr_];
    const float s = exp2f(P[mem[0]].ls), is = 1/s;
    double sa = 0, z = 0, N = 0;
    for( int m = 0; mem[m]>=0; m++ ) {
      const Ten& t = P[mem[m]];
      N += double(t.q.size());
      for( float x : t.q ) { const float a = fabsf(x)*is; sa += a; z += a<0.5f; }
    }
    const double nz = std::max(1.0, N-z);
    const double th = 1-1/std::max(1.0001, sa/nz);
    const double pz = std::min(1-1e-4, std::max(1e-4, z/N));
    const double bits = -z*log2(pz)-nz*log2((1-pz)*0.5)-nz*log2(1-th)-(sa-nz)*log2(th);
    if( gr ) {
      const double slope = -log2(th);
      const double c1 = std::max(slope, log2(pz)-log2((1-pz)*0.5*(1-th)));
      double g = 0;
      for( int m = 0; mem[m]>=0; m++ ) {
        const Ten& t = P[mem[m]];
        float* G = gr[m];
        for( size_t i = 0; i<t.w.size(); i++ ) {
          const float x = t.w[i]*is;
          const float sl = float(fabsf(x)<1 ? c1 : slope)*scale;
          G[i] += (x>0 ? sl : -sl)*is;
          g -= sl*fabsf(x)*0.693147f;
        }
      }
      *gs += g;
    }
    return bits;
  }
  double Model() const { double s = 0; for( int k = 0; k<NT_GRPS; k++ ) s += ModelBits(k); return s/8; }

  void Quantize() {
    for( int k = 0; k<NT_N; k++ ) {
      Ten& t = P[k];
      if( !qon ) t.q = t.w;
      else {
        const float s = exp2f(t.ls), is = 1/s;
        for( size_t i = 0; i<t.w.size(); i++ ) t.q[i] = std::min(float(NET_QLIM), std::max(-float(NET_QLIM), nearbyintf(t.w[i]*is)))*s;
      }
      if( Transposed(k) ) for( int i = 0; i<t.r; i++ ) for( int j = 0; j<t.c; j++ ) t.wt[size_t(j)*t.r+i] = t.q[size_t(i)*t.c+j];
    }
  }

  void StartQuant() {
    qon = true;
    for( auto& mem : kStepGrp ) {
      double s2 = 0, mx = 0, N = 0;
      for( int m = 0; mem[m]>=0; m++ ) {
        for( float x : P[mem[m]].w ) { s2 += x*x; mx = std::max(mx, double(fabsf(x))); }
        N += double(P[mem[m]].w.size());
      }
      const double rms = sqrt(s2/N)+1e-6;
      const float ls = float(log2(std::max(rms*o.qs, mx/NET_QLIM)));
      for( int m = 0; mem[m]>=0; m++ ) P[mem[m]].ls = ls;
    }
  }

  // Adam on step group k, from the gradients of lane groups g0 to g1-1
  void Update(int gk, long it, float lr, int g0, int g1) {
    const int* mem = kStepGrp[gk];
    std::vector<float> gv[4];
    float* gp[4] = {};
    for( int m = 0; mem[m]>=0; m++ ) {
      const size_t N = P[mem[m]].w.size();
      gv[m].assign(N, 0.f);
      for( int gi = g0; gi<g1; gi++ ) { const float* s = P[mem[m]].g[gi%nb].data(); for( size_t i = 0; i<N; i++ ) gv[m][i] += s[i]; }
      gp[m] = gv[m].data();
    }
    Ten& L = P[mem[0]];
    double gs = 0;
    if( qon ) {
      const float s = exp2f(L.ls), is = 1/s;
      for( int m = 0; mem[m]>=0; m++ ) {
        const Ten& t = P[mem[m]];
        for( size_t i = 0; i<t.w.size(); i++ ) gs += gp[m][i]*(t.q[i]*is-t.w[i]*is)*s*0.693147f;   // through the rounding
      }
      if( lamt>0 ) ModelBits(gk, gp, &gs, lamt*0.693147f/(nw*ns));
    }
    const float b1 = 0.9f, b2 = 0.999f, bc1 = 1-powf(b1, float(it+1)), bc2 = 1-powf(b2, float(it+1));
    const float step = lr/bc1, ib2 = 1/bc2, dec = mem[0]!=NT_G ? lr*o.wd : 0;
    for( int m = 0; mem[m]>=0; m++ ) {
      Ten& t = P[mem[m]];
      const float* g = gp[m];
      for( size_t i = 0; i<t.w.size(); i++ ) {
        t.m[i] = b1*t.m[i]+(1-b1)*g[i];
        t.v[i] = b2*t.v[i]+(1-b2)*g[i]*g[i];
        t.w[i] -= dec*t.w[i]+step*t.m[i]/(sqrtf(t.v[i]*ib2)+1e-6f);
      }
    }
    if( qon ) {
      L.lm = b1*L.lm+(1-b1)*float(gs);
      L.lv = b2*L.lv+(1-b2)*float(gs*gs);
      L.ls -= 0.5f*lr*L.lm/bc1/(sqrtf(L.lv*ib2)+1e-6f);
      for( int m = 1; mem[m]>=0; m++ ) P[mem[m]].ls = L.ls;
    }
  }

  double Eval() {
    Host(false);
    Quantize();
    TakeLoss();
    for( int w = 0; w<nw; w++ ) pool.Run(ng, [&](int gi, int) { Window(gi, w, false); });
    return TakeLoss();
  }

  // the schedule at fraction fr of training: the bank's fade-in, the size
  // penalty (the quantizer is started by the caller)
  void Schedule(double fr) {
    alpha = fr<o.x0 ? 0.f : float(std::min(1.0, (fr-o.x0)/std::max(1e-9, double(o.xa-o.x0))));
    lamt = !qon ? 0.f : float(o.lam*std::min(1.0, std::max(0.0, (fr-o.r0)/std::max(1e-9, double(o.r1-o.r0)))));
  }
  float LrScale(long it, double fr) const { return it<o.wu ? float(it+1)/o.wu : 0.5f*(1+cosf(3.14159265f*float(fr)))+0.01f; }
  // the epochs whose loss is printed (-v), and those that may end the
  // training: once the size penalty is in full force, is the network still
  // above the bank alone?  Then it will not be kept (book1 and wcc386 are
  // well below by then; f05_200.bmp's network never gets there)
  bool Prints(int E) const { return o.verbose && (E%std::max(1, o.epochs/10)==0 || E==o.epochs-1); }
  bool Checks(int E) const { return give_up>0 && qon && double(E+1)/o.epochs>=o.r1+0.05 && E<o.epochs-1; }
  // the end of epoch E at a loss of `loss` bytes; true: give up
  bool EpochEnd(int E, double loss, double t0) {
    if( !Prints(E) && !Checks(E) ) return false;
    const double m = qon ? Model() : 0;
    if( Prints(E) ) Say("    epoch %3d: data %.0f B, model %.0f B, %.1fs\n", E, loss, m, wall()-t0);
    if( !Checks(E) || loss+m<=give_up ) return false;
    if( o.verbose ) Say("    epoch %3d: data %.0f B + model %.0f B, above the bank's %.0f B: stopped\n", E, loss, m, give_up);
    return gave_up = true;
  }
  double TakeLoss() { double s = 0; for( auto& g : G ) { s += g.loss; g.loss = 0; } return s/8; }

  // the training loop on the host: a team of nt threads (j: this one), one
  // lane group each at a time, meeting at the team's spin barriers
  struct HostRun {
    explicit HostRun(int nt) : bar(nt) {}
    SpinBarrier bar;
    std::atomic<int> cg{0}, ck{0};
    // halt: written by member 0 before a window's first barrier only, read
    // by everyone after it
    std::atomic<bool> halt{false};
    long it = 0;
  };
  void HostTrain(HostRun& R, int j, double t0) {
    SpinBarrier& bar = R.bar;
    const long tot = long(o.epochs)*nw*ns;
    if( j==0 ) { Host(true); R.it = 0; R.halt = false; }
    for( int E = 0; E<o.epochs; E++ )
      for( int q = 0; q<nw*ns; q++ ) {
        const int w = q/ns, g0 = q%ns*nb, g1 = std::min(ng, g0+nb);
        if( j==0 ) {
          if( q==0 && E>0 && EpochEnd(E-1, TakeLoss(), t0) ) R.halt = true;
          const double fr = double(R.it)/tot;
          if( !qon && fr>=o.qf ) StartQuant();
          Schedule(fr);
          Quantize();
          R.cg = g0; R.ck = 0;
        }
        bar.Wait();
        if( R.halt ) { if( j==0 ) wins = R.it; return; }
        for( int gi; (gi = R.cg.fetch_add(1))<g1; ) Window(gi, w, true);
        bar.Wait();
        const double fr = double(R.it)/tot;
        const float lrs = LrScale(R.it, fr);
        for( int k; (k = R.ck.fetch_add(1))<NT_GRPS; ) {
          Update(k, R.it, o.lr*lrs, g0, g1);
          if( o.ema>0 && fr>0.8 )
            for( int m = 0; kStepGrp[k][m]>=0; m++ ) {
              Ten& t = P[kStepGrp[k][m]];
              if( t.avg.empty() ) t.avg = t.w;
              else for( size_t i = 0; i<t.w.size(); i++ ) t.avg[i] = o.ema*t.avg[i]+(1-o.ema)*t.w[i];
            }
        }
        bar.Wait();
        if( j==0 ) { R.it++; g_prog.Add(1); }
      }
    if( j==0 ) { EpochEnd(o.epochs-1, TakeLoss(), t0); wins = R.it; }
  }

  // after the training loop (the device's for a batch, or HostTrain) that
  // started at t0: the last weights or their average, whichever codes
  // smaller; returns the estimated segment cost in bytes (model + data)
  double Finish(double t0) {
    if( gave_up ) { train_s = wall()-t0; dbytes = give_up; mbytes = 0; return 2*give_up+1; }
    if( !qon ) StartQuant();                    // too few windows: the model is integers anyway
    // the data's cost of the weights: the device's (a batch's trainer), or
    // the host's pass over the segment
    auto eval = [&](int k) { if( dev_eval[k]<0 ) return Eval(); Quantize(); return dev_eval[k]; };
    double a = eval(0), m = Model();
    if( o.ema>0 && !P[0].avg.empty() ) {
      for( auto& t : P ) std::swap(t.w, t.avg);
      const double a2 = eval(1), m2 = Model();
      if( o.verbose ) Say("    last %.0f+%.0f, average %.0f+%.0f\n", a, m, a2, m2);
      if( a2+m2<a+m ) { a = a2; m = m2; }
      else { for( auto& t : P ) std::swap(t.w, t.avg); Quantize(); }
    }
    dbytes = a; mbytes = m;
    train_s = wall()-t0;
    if( o.verbose>1 ) {
      static const char* nm[NT_GRPS] = {"E", "Z", "R", "C", "O", "V", "G"};
      for( int k = 0; k<NT_GRPS; k++ ) {
        size_t nz = 0, N = 0;
        for( int m = 0; kStepGrp[k][m]>=0; m++ ) { N += P[kStepGrp[k][m]].q.size(); for( float x : P[kStepGrp[k][m]].q ) nz += x!=0; }
        Say("      %-2s %6zu w, %6zu nonzero, %6.0f B, step %.5f\n", nm[k], N, nz, ModelBits(k)/8, exp2f(P[kStepGrp[k][0]].ls));
      }
    }
    return a+m;
  }

  // the integer network of the current weights
  void Export(NetInt& I) const {
    I.c = sh;
    float s[NT_N];
    for( int k = 0; k<NT_N; k++ ) {
      s[k] = exp2f(P[k].ls);
      I.q[k].resize(P[k].w.size());
      for( size_t i = 0; i<P[k].w.size(); i++ ) I.q[k][i] = int(lrintf(P[k].q[i]/s[k]));
    }
    const double F = double(1ll<<NET_F);
    auto m = [&](double x) { return (long long)llround(std::min(std::max(x*F, -double(NET_MLIM)), double(NET_MLIM))); };
    for( int g = 0; g<3; g++ ) {
      I.M[NT_ZX+g] = m(double(s[NT_ZX+g])*s[NT_E]*32);
      I.M[NT_ZH+g] = m(double(s[NT_ZH+g])/4);
      I.M[NT_ZB+g] = m(double(s[NT_ZB+g])*32);
    }
    I.M[NT_E] = 0;
    I.M[NT_O] = m(double(s[NT_O])/4);
    I.M[NT_G] = m(double(s[NT_G])*2);
    I.M[NT_GB] = m(double(s[NT_GB])*256);
    I.M[NT_V] = m(double(s[NT_V])*8);
    I.M[NT_VB] = m(double(s[NT_VB])*256);
  }
};
