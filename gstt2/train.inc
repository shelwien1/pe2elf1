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
// The threads take a step's lane groups one at a time, then its updates (the
// gradients summed in group order, Adam, by tensor), from whichever network
// of a batch has work.  The model does not depend on the thread count.

typedef float v16f __attribute__((vector_size(64)));
typedef float v16u __attribute__((vector_size(64), aligned(4)));      // at any address
typedef float v8f __attribute__((vector_size(32)));
typedef float v4f __attribute__((vector_size(16)));
typedef int16_t v16s __attribute__((vector_size(32)));     // 16 lanes; or 8 lanes of two columns
typedef int32_t v16i __attribute__((vector_size(64)));
typedef uint32_t v16w __attribute__((vector_size(64)));
static INLINE v16f vs(float x) { return x-(v16f){}; }
// to the nearest integer, ties to even, |x| < 2^22
static INLINE v16i vrint(v16f x) { return __builtin_convertvector((x+12582912.0f)-12582912.0f, v16i); }
static INLINE v16f ld(const float* p) { return *(const v16u*)p; }
// to the nearest integers as 16 bits (|x| < 2^15): with AVX2 by the CPU's
// rounding (ties to even by default, as vrint)
static INLINE v16s vrint16(v16f x) {
#if defined(__AVX2__)
  __m256 a, b;
  memcpy(&a, &x, 32); memcpy(&b, (const char*)&x+32, 32);
  return (v16s)_mm256_permute4x64_epi64(_mm256_packs_epi32(_mm256_cvtps_epi32(a), _mm256_cvtps_epi32(b)), 0xD8);
#else
  return __builtin_convertvector(vrint(x), v16s);
#endif
}
// by halves: the same sum whatever the vectors' width
static INLINE float hsum(v16f a) {
  const v8f b = __builtin_shufflevector(a, a, 0, 1, 2, 3, 4, 5, 6, 7)+__builtin_shufflevector(a, a, 8, 9, 10, 11, 12, 13, 14, 15);
  const v4f c = __builtin_shufflevector(b, b, 0, 1, 2, 3)+__builtin_shufflevector(b, b, 4, 5, 6, 7), d = c+__builtin_shufflevector(c, c, 2, 3, 0, 1);
  return d[0]+d[1];
}
static INLINE v16f vabs(v16f a) { return (v16f)((v16w)a&0x7fffffffu); }
// sums in double by 16 lanes, element i in lane i % 16, then lane by lane:
// the same with any vectors' width, and not one chain of dependent adds (a
// sum over a step group's weights as one chain was 7% of the training)
typedef double v16d __attribute__((vector_size(128)));
static INLINE v16d vd(v16f a) { return __builtin_convertvector(a, v16d); }
static double Lanes(const v16d& a) { double s = 0; for( int l = 0; l<16; l++ ) s += a[l]; return s; }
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
// AVX-VNNI (vpdpwssd on 256 bits: Alder Lake, Sapphire Rapids and later):
// the trainer's integer products use it when the CPU has it, in builds
// without it as well (the same sums)
#if defined(__AVX2__) && !defined(__AVXVNNI__) && !defined(GSTT2_NO_VNNI) && ((defined(__clang__) && __clang_major__>=12) || (!defined(__clang__) && defined(__GNUC__) && __GNUC__>=11))
#define TRAIN_VNNI 1
static bool HasAvxVnni() {
  unsigned r[4];
  auto id = [&](unsigned leaf, unsigned sub) {
#if defined(_MSC_VER) && !defined(__clang__)
    int x[4]; __cpuidex(x, int(leaf), int(sub)); memcpy(r, x, 16);
#else
    __asm__ __volatile__("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
#endif
  };
  id(0, 0);
  if( r[0]<7 ) return false;
  id(7, 1);
  return (r[0]>>4)&1;
}
static const bool g_vnni = HasAvxVnni();
#endif

// e^x, |x| < 80; relative error ~2e-7
static INLINE v16f vexp(v16f x) {
#pragma clang fp contract(fast)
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

// waits for f() without sleeping, for about 0.15 ms, or (far) 2 ms more, in
// which other threads may have the processor; false: it did not come.  A
// thread that sleeps is 0.1 ms late, 3% of a step
template <class F> static bool SpinFor(F f, bool far) {
  for( int i = 0; i<4000; i++ ) {
    if( f() ) return true;
#if defined(__SSE2__)
    _mm_pause();
#endif
  }
  if( far ) for( const double t = wall(); wall()-t<0.002; std::this_thread::yield() ) if( f() ) return true;
  return false;
}

struct NetTrainer;
// a device that does a part of a network's steps for the host (net_cl.inc):
// the windows of some of a step's lane groups.  It keeps nothing from one
// step to the next, so that any step can be divided in any way, or not at all
struct TrainAide {
  virtual ~TrainAide() {}
  virtual void Go(NetTrainer& T, int w, int g0, int n) = 0;    // begins window w of the groups g0 to g0+n-1 (w<0: the evaluation of all)
  virtual bool Wait(NetTrainer& T) = 0;                        // their gradients, states and losses are in T; false: it failed
  virtual void Quit() = 0;                                     // the network is trained
};
// how many of a step's nb lane groups the aide does: by what the steps take.
// A trial takes the shares in turn, a few steps of each, and goes round
// several times: other programs slow the steps of some moments, and that is
// not the share's.  The first trial has all of 0 to nb (without those that are
// far behind after a round), later ones the best and its neighbours; one that
// begins with all again is due when the host's products change (Again)
struct AideSplit {
  enum { ROUNDS = 6, STEPS = 4 };                // the first of the STEPS does not count: what it needs is elsewhere in the caches
  int nb = 0, n = 0, best = 0;                   // the share of the next step; the best one
  std::vector<int> c;                            // on trial; none: the best is in use
  std::vector<std::vector<double>> s;            // their steps' times
  int round = 0, k = 0, i = 0;
  double next = 0, gap = 1;                      // the next trial's time
  static double Low(std::vector<double> v) { const size_t q = v.size()/3; std::nth_element(v.begin(), v.begin()+q, v.end()); return v[q]; }
  void Try(int a, int b) {
    c.clear();
    for( int x = std::max(0, a); x<=std::min(nb, b); x++ ) c.push_back(x);
    s.assign(c.size(), {});
    round = k = i = 0; n = c[0];
  }
  void Start(int b) { *this = AideSplit(); nb = b; Try(0, nb); }
  void Again() { if( nb ) { gap = 1; Try(0, nb); } }
  // a step took dt, up to the time t
  void Took(double dt, double t) {
    if( c.empty() ) { if( t>=next ) Try(best-1, best+1); return; }
    if( i ) s[k].push_back(dt);
    if( ++i<STEPS ) return;
    i = 0;
    if( ++k<int(c.size()) ) { n = c[k]; return; }
    k = 0; round++;
    std::vector<double> m;
    for( const auto& v : s ) m.push_back(Low(v));
    const double lo = *std::min_element(m.begin(), m.end());
    best = c[std::min_element(m.begin(), m.end())-m.begin()];
    if( round==ROUNDS ) { c.clear(); n = best; next = t+gap; gap = std::min(gap*2, 5.0); return; }
    for( int x = int(c.size()); x--; ) if( m[x]>lo*1.5 ) { c.erase(c.begin()+x); s.erase(s.begin()+x); }
    n = c[0];
  }
};

struct NetTrainer {
  struct Ten {
    int r = 0, c = 0;
    std::vector<float> w, q, m, v, avg, wt;   // latent, quantized, Adam, average; q transposed (the backward pass's matrices)
    std::vector<int16_t> k, kt;               // once quantized: q / step, and transposed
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
  std::string by;                             // who trained it, where there are several
  double give_up = 0;                         // stop when model + data stays above this (bytes; 0: never)
  bool gave_up = false;
  long wins = 0;                              // steps of the last training loop
  double dev_eval[2] = {-1, -1};              // the training loop's data bytes of the last weights and their average (-1: none)
  std::string* log = 0;                       // -v's lines go here (0: to stderr)

  struct Grp {                                // a group's state between windows
    std::vector<v16f> h;                      // the hidden state where the last window ended
    double loss = 0;
  };
  std::vector<Grp> G;
  // a window's activations, the backward pass's input: a thread's own,
  // whichever group and trainer it works on (0.65 MB for h64 e32 T32, and
  // 0.45 as OG takes them; a group's own were 140 MB for a segment of 1312
  // lanes, a step's groups elsewhere in memory each step)
  struct Act {
    std::vector<v16f> x, h, z, r, c, dy, dg;   // by step; the backward pass leaves dz, dr and dc in z, r and c
    std::vector<v16f> px, ph, pr, pa;          // OG's panels of x, of h, of r*h, of the other side
    std::vector<v16s> h2, ix, ih, ir, ia;      // integer: the states as column pairs; OG's panels
    std::vector<int> sym;
    // integer, by symbol: each lane and step's slot (the window's distinct
    // symbols), each symbol's (-1: none yet), each slot's symbol; the gates'
    // tables (3 x h x slots), the gradients' sums (3 x slots x h), the sums
    // and E's rows 16 slots a vector, as pairs and as OG's panels
    std::vector<int> slot, first, us;
    std::vector<float> tab, dsum;
    std::vector<v16f> di, ei;
    std::vector<v16s> xs, pd, pe;
  };
  enum { MAX_SLOTS = 272 };                    // 257 symbols, 16 a vector
  Act& Acts() const {
    static thread_local Act a;
    const size_t T = size_t(o.T), h = size_t(o.h)+OG_Q, e = size_t(o.e)+OG_Q;
    if( a.z.size()<T*h || a.x.size()<T*e || a.dg.size()<T ) {
      auto need = [](std::vector<v16f>& v, size_t k) { if( v.size()<k ) v.resize(k); };
      for( auto* v : {&a.z, &a.r, &a.c, &a.pr, &a.pa} ) need(*v, T*h);
      for( auto* v : {&a.h, &a.ph} ) need(*v, (T+1)*h);
      for( auto* v : {&a.x, &a.dy, &a.px} ) need(*v, T*e);
      need(a.pa, T*e); need(a.dg, T);
      auto need2 = [](std::vector<v16s>& v, size_t k) { if( v.size()<k ) v.resize(k); };
      need2(a.h2, (T+1)*h); need2(a.ih, (T+1)*h); need2(a.ir, T*h); need2(a.ia, T*h); need2(a.ix, T*e); need2(a.ia, T*e);
      if( a.sym.size()<T*16 ) a.sym.resize(T*16);
    }
    if( a.slot.size()<T*16 ) a.slot.resize(T*16);
    if( a.first.empty() ) { a.first.assign(MAX_SLOTS, -1); a.us.resize(MAX_SLOTS); }
    const size_t H = size_t(o.h), E = size_t(o.e);
    if( a.tab.size()<3*H*MAX_SLOTS ) {
      a.tab.resize(3*H*MAX_SLOTS); a.dsum.resize(3*H*MAX_SLOTS);
      a.di.resize(3*H*(MAX_SLOTS/16)); a.pd.resize((H+OG_Q)*(MAX_SLOTS/16));
    }
    if( a.ei.size()<E*(MAX_SLOTS/16) ) { a.ei.resize(E*(MAX_SLOTS/16)); a.xs.resize(E*(MAX_SLOTS/16)); a.pe.resize((E+OG_Q)*(MAX_SLOTS/16)); }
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
  // back to the weights w0, as before any training
  typedef std::vector<std::vector<float>> Weights;
  Weights Latent() const { Weights w; for( auto& t : P ) w.push_back(t.w); return w; }
  void Reset(const Weights& w0) {
    for( int k = 0; k<NT_N; k++ ) {
      Ten& t = P[k];
      t.w = w0[k]; t.avg.clear();
      std::fill(t.m.begin(), t.m.end(), 0.f); std::fill(t.v.begin(), t.v.end(), 0.f);
      t.ls = t.lm = t.lv = 0;
    }
    qon = gave_up = false;
    dev_eval[0] = dev_eval[1] = -1;
    wins = 0;
  }
  // what another trainer of the same segment made of the network
  void Take(NetTrainer& o2) {
    for( int k = 0; k<NT_N; k++ ) std::swap(P[k], o2.P[k]);
    qon = o2.qon; alpha = o2.alpha; lamt = o2.lamt; gave_up = o2.gave_up; wins = o2.wins;
    dev_eval[0] = o2.dev_eval[0]; dev_eval[1] = o2.dev_eval[1];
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
  // MV and OG are most of the host's training.  Their multiply-adds are fused
  // (the program is built with -ffp-contract=off; the host's model need not
  // match a device's).  Only sums with one product a step are: which of two
  // to fuse is the compiler's choice, and AVX2 and AVX-512 builds then trained
  // different models.  They keep as many sums as there are registers and OG
  // reads its inputs packed: for h64, with AVX2 on Ice Lake, an MV takes 1.44
  // us (4 rows a pass 1.61, 8 spill: 2.43) and an OG 60 (89 for 4 x 4
  // unpacked); with AVX-512 1.41 and 46 (62).
#if defined(__AVX512F__)
  enum { MV_ROWS = 8, OG_P = 4, OG_Q = 4 };
#else
  enum { MV_ROWS = 6, OG_P = 2, OG_Q = 3 };
#endif
  template <int N> static INLINE void Rows(const float* W, int C, const v16f* in, v16f* out, bool acc) {
#pragma clang fp contract(fast)
    v16f a[N];
    for( int k = 0; k<N; k++ ) a[k] = acc ? out[k] : vs(0);
    for( int j = 0; j<C; j++ ) { const v16f x = in[j]; for( int k = 0; k<N; k++ ) a[k] += x*W[size_t(k)*C+j]; }
    for( int k = 0; k<N; k++ ) out[k] = a[k];
  }
  // out[i] (+)= sum_j W[i][j] in[j]
  static NOINLINE void MV(const float* W, int R, int C, const v16f* in, v16f* out, bool acc) {
    int i = 0;
    for( ; i+MV_ROWS<=R; i += MV_ROWS ) Rows<MV_ROWS>(W+size_t(i)*C, C, in, out+i, acc);
    for( ; i+4<=R; i += 4 ) Rows<4>(W+size_t(i)*C, C, in, out+i, acc);
    for( ; i<R; i++ ) Rows<1>(W+size_t(i)*C, C, in, out+i, acc);
  }
  // T steps of R rows a as panels of N rows by time: by row, 32 steps of 64
  // rows are 4 KB apart, all in the same few sets of the L1
  template <int N> static void Pack(const v16f* a, int R, int T, v16f* p) {
    for( int i = 0; i<R; i += N ) for( int t = 0; t<T; t++ ) for( int k = 0; k<N; k++ ) *p++ = i+k<R ? a[size_t(t)*R+i+k] : vs(0);
  }
  // Gr[i][j] += sum_t sum_lanes a[t][i] b[t][j], from a's panels of OG_P and
  // b's of OG_Q, of T steps each; b's have TB, from the first or a later one
  static NOINLINE void OG(float* Gr, int R, int C, const v16f* pa, const v16f* pb, int T, int TB) {
#pragma clang fp contract(fast)
    for( int i0 = 0; i0<R; i0 += 8 ) for( int j = 0; j<C; j += OG_Q ) for( int i = i0; i<std::min(R, i0+8); i += OG_P ) {
      const float *A = (const float*)(pa+size_t(i)*T), *B0 = (const float*)(pb+size_t(j)*TB);
      const int cp = std::min<int>(OG_P, R-i), cq = std::min<int>(OG_Q, C-j);
#if defined(__AVX512F__)
      v16f s[OG_P][OG_Q] = {};
      for( int t = 0; t<T; t++, A += OG_P*16, B0 += OG_Q*16 )
        for( int q = 0; q<OG_Q; q++ ) { const v16f b = *(const v16f*)(B0+q*16); for( int p = 0; p<OG_P; p++ ) s[p][q] += *(const v16f*)(A+p*16)*b; }
      for( int p = 0; p<cp; p++ ) for( int q = 0; q<cq; q++ ) Gr[size_t(i+p)*C+j+q] += hsum(s[p][q]);
#else
      v8f s[2][OG_P][OG_Q] = {};
      for( int t = 0; t<T; t++, A += OG_P*16, B0 += OG_Q*16 ) for( int f = 0; f<2; f++ ) {
        v8f a[OG_P];
        for( int p = 0; p<OG_P; p++ ) a[p] = *(const v8f*)(A+p*16+f*8);
        for( int q = 0; q<OG_Q; q++ ) { const v8f b = *(const v8f*)(B0+q*16+f*8); for( int p = 0; p<OG_P; p++ ) s[f][p][q] += a[p]*b; }
      }
      for( int p = 0; p<cp; p++ ) for( int q = 0; q<cq; q++ ) Gr[size_t(i+p)*C+j+q] += hsum(__builtin_shufflevector(s[0][p][q], s[1][p][q], 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15));
#endif
    }
  }
  // ---- integer products, once the weights are on their grid ----
  // The weights are integers (|k| <= 2047) at their group's step; the inputs
  // are rounded to 16 bits: a state at 2^-AB (|h| <= 1), a gradient at a
  // power of 2 of its own, and E's rows exactly.  The sums are exact, the
  // same with any instructions: the bits are chosen so that no int32
  // overflows (C products of 2^11 * 2^AB, AB = 19 - log2 C).  Twice the
  // speed of the float products with AVX2, VNNI or not.  Without AVX2 the
  // float products stay.
  static int Log2Up(int x) { int b = 0; while( (1<<b)<x ) b++; return b; }
  // at most 14: a value scaled below 2^15 could round to 2^15
  static int Bits(int C) { return std::min(14, 19-Log2Up(C)); }
  // in (C columns) at scale sc as pairs of columns, lanes 0-7 then 8-15:
  // lane l's int32 holds column 2p in its low half and 2p+1 in its high
  static void Pairs(const v16f* in, int C, v16f sc, v16s* o) {
    for( int p = 0; p<C/2; p++ ) {
#if defined(__AVX2__)
      const v16f a = in[2*p]*sc, b = in[2*p+1]*sc;
      for( int f = 0; f<2; f++ ) {
        __m256 x, y;
        memcpy(&x, (const char*)&a+32*f, 32); memcpy(&y, (const char*)&b+32*f, 32);
        const __m256i v = _mm256_blend_epi16(_mm256_cvtps_epi32(x), _mm256_slli_epi32(_mm256_cvtps_epi32(y), 16), 0xAA);
        memcpy((char*)&o[2*p]+32*f, &v, 32);
      }
#else
      const v16w a = (v16w)vrint(in[2*p]*sc), b = (v16w)vrint(in[2*p+1]*sc);
      const v16w v = (a&0xffffu)|(b<<16);
      memcpy(&o[2*p], &v, 64);
#endif
    }
  }
  // a power of 2 per lane that takes g's largest magnitude below 2^bits;
  // inv: its inverse
  static v16f LaneScale(const v16f* g, int C, int bits, v16f& inv) {
    v16f m = vs(0);
    for( int j = 0; j<C; j++ ) m = vmax(m, vabs(g[j]));
    const v16i ex = (v16i)m>>23;                // m < 2^(ex-126)
    v16i f = 253+bits-ex;
    f = f<1 ? 1 : f;
    f = ex==0 ? 127 : f>253 ? 253 : f;
    inv = (v16f)((254-f)<<23);
    return (v16f)(f<<23);
  }
  // the same for a whole window's gradients (one scale)
  static float WinScale(const v16f* g, size_t n, int bits) {
    v16f m = vs(0);
    for( size_t j = 0; j<n; j++ ) m = vmax(m, vabs(g[j]));
    float x = 0;
    for( int l = 0; l<16; l++ ) x = std::max(x, m[l]);
    if( !(x>1e-30f) ) return 1;
    int ex;
    frexpf(x, &ex);                             // x < 2^ex
    return ldexpf(1, bits-ex);
  }
  enum { OGI_P = 2, OGI_Q = 4 };
  template <int N> static void PackI(const v16f* a, int R, int T, float sc, v16s* p) {
    for( int i = 0; i<R; i += N ) for( int t = 0; t<T; t++ ) for( int k = 0; k<N; k++ )
      *p++ = i+k<R ? vrint16(a[size_t(t)*R+i+k]*sc) : v16s{};
  }
#if defined(__AVX2__)
  enum { INT_PRODUCTS = 1 };
  template <int N> static INLINE void RowsI(const int16_t* W, int C, const v16s* in, v16f sc, v16f* out, bool acc) {
    v16i s[N];
    __m256i a[N][2];
    for( int k = 0; k<N; k++ ) a[k][0] = a[k][1] = _mm256_setzero_si256();
    for( int p = 0; p<C/2; p++ ) {
      const __m256i x0 = (__m256i)in[2*p], x1 = (__m256i)in[2*p+1];
      for( int k = 0; k<N; k++ ) {
        int32_t wp;
        memcpy(&wp, W+size_t(k)*C+2*p, 4);
        const __m256i w = _mm256_set1_epi32(wp);
        a[k][0] = _mm256_add_epi32(a[k][0], _mm256_madd_epi16(x0, w));
        a[k][1] = _mm256_add_epi32(a[k][1], _mm256_madd_epi16(x1, w));
      }
    }
    for( int k = 0; k<N; k++ ) { memcpy(&s[k], &a[k][0], 32); memcpy((char*)&s[k]+32, &a[k][1], 32); }
    for( int k = 0; k<N; k++ ) { const v16f f = __builtin_convertvector(s[k], v16f)*sc; out[k] = acc ? out[k]+f : f; }
  }
#if defined(TRAIN_VNNI) || defined(__AVXVNNI__)
#if defined(TRAIN_VNNI)
#define TRAIN_VNNI_ATTR __attribute__((target("avx2,avxvnni")))
#else
#define TRAIN_VNNI_ATTR
#endif
  template <int N> TRAIN_VNNI_ATTR static INLINE void RowsV(const int16_t* W, int C, const v16s* in, v16f sc, v16f* out, bool acc) {
    __m256i a[N][2];
    for( int k = 0; k<N; k++ ) a[k][0] = a[k][1] = _mm256_setzero_si256();
    for( int p = 0; p<C/2; p++ ) {
      const __m256i x0 = (__m256i)in[2*p], x1 = (__m256i)in[2*p+1];
      for( int k = 0; k<N; k++ ) {
        int32_t wp;
        memcpy(&wp, W+size_t(k)*C+2*p, 4);
        const __m256i w = _mm256_set1_epi32(wp);
        a[k][0] = _mm256_dpwssd_avx_epi32(a[k][0], x0, w);
        a[k][1] = _mm256_dpwssd_avx_epi32(a[k][1], x1, w);
      }
    }
    for( int k = 0; k<N; k++ ) {
      v16i s;
      memcpy(&s, &a[k][0], 32); memcpy((char*)&s+32, &a[k][1], 32);
      const v16f f = __builtin_convertvector(s, v16f)*sc;
      out[k] = acc ? out[k]+f : f;
    }
  }
  TRAIN_VNNI_ATTR static NOINLINE void MVV(const int16_t* K, int R, int C, const v16s* in, v16f sc, v16f* out, bool acc) {
    int i = 0;
    for( ; i+4<=R; i += 4 ) RowsV<4>(K+size_t(i)*C, C, in, sc, out+i, acc);
    for( ; i<R; i++ ) RowsV<1>(K+size_t(i)*C, C, in, sc, out+i, acc);
  }
#endif
  // out[i] (+)= sc * sum_j K[i][j] in[j], in as Pairs
  static NOINLINE void MVI(const int16_t* K, int R, int C, const v16s* in, v16f sc, v16f* out, bool acc) {
#if defined(__AVXVNNI__)
    return MVV(K, R, C, in, sc, out, acc);
#elif defined(TRAIN_VNNI)
    if( g_vnni ) return MVV(K, R, C, in, sc, out, acc);
#endif
    int i = 0;
    for( ; i+4<=R; i += 4 ) RowsI<4>(K+size_t(i)*C, C, in, sc, out+i, acc);
    for( ; i<R; i++ ) RowsI<1>(K+size_t(i)*C, C, in, sc, out+i, acc);
  }
  // Gr[i][j] += sc * sum_t sum_lanes a[t][i] b[t][j], from PackI's panels of
  // OGI_P and OGI_Q (b's of TB steps); each int32 sums 2 lanes of T steps
  static NOINLINE void OGI(float* Gr, int R, int C, const v16s* pa, const v16s* pb, int T, int TB, double sc) {
    for( int i0 = 0; i0<R; i0 += 8 ) for( int j = 0; j<C; j += OGI_Q ) for( int i = i0; i<std::min(R, i0+8); i += OGI_P ) {
      const v16s *A = pa+size_t(i)*T, *B = pb+size_t(j)*TB;
      int32_t s[OGI_P][OGI_Q][8];
      __m256i a[OGI_P][OGI_Q];
      for( int p = 0; p<OGI_P; p++ ) for( int q = 0; q<OGI_Q; q++ ) a[p][q] = _mm256_setzero_si256();
      for( int t = 0; t<T; t++, A += OGI_P, B += OGI_Q ) {
        __m256i x[OGI_P];
        for( int p = 0; p<OGI_P; p++ ) x[p] = (__m256i)A[p];
        for( int q = 0; q<OGI_Q; q++ ) { const __m256i y = (__m256i)B[q]; for( int p = 0; p<OGI_P; p++ ) a[p][q] = _mm256_add_epi32(a[p][q], _mm256_madd_epi16(x[p], y)); }
      }
      memcpy(s, a, sizeof(s));
      for( int p = 0; p<std::min<int>(OGI_P, R-i); p++ ) for( int q = 0; q<std::min<int>(OGI_Q, C-j); q++ ) {
        long long z = 0;
        for( int l = 0; l<8; l++ ) z += s[p][q][l];
        Gr[size_t(i+p)*C+j+q] += float(double(z)*sc);
      }
    }
  }
  // row T of a table at the 16 lanes' slots
  static INLINE v16f Gather(const float* T, const int* sl) {
    const __m256 a = _mm256_i32gather_ps(T, _mm256_loadu_si256((const __m256i*)sl), 4);
    const __m256 b = _mm256_i32gather_ps(T, _mm256_loadu_si256((const __m256i*)(sl+8)), 4);
    v16f r;
    memcpy(&r, &a, 32); memcpy((char*)&r+32, &b, 32);
    return r;
  }
  // D[sl[l]][i] += g[i][l], h rows (a multiple of 8), lane by lane (8 x 8
  // transposes)
  static void AddCols(const v16f* g, int h, const int* sl, float* D) {
    for( int f = 0; f<2; f++ ) for( int i0 = 0; i0<h; i0 += 8 ) {
      __m256 r[8], t[8], u[8];
      for( int k = 0; k<8; k++ ) r[k] = _mm256_loadu_ps((const float*)&g[i0+k]+f*8);
      for( int k = 0; k<8; k += 2 ) { t[k] = _mm256_unpacklo_ps(r[k], r[k+1]); t[k+1] = _mm256_unpackhi_ps(r[k], r[k+1]); }
      for( int k = 0; k<8; k += 4 ) {
        u[k] = _mm256_shuffle_ps(t[k], t[k+2], 0x44); u[k+1] = _mm256_shuffle_ps(t[k], t[k+2], 0xEE);
        u[k+2] = _mm256_shuffle_ps(t[k+1], t[k+3], 0x44); u[k+3] = _mm256_shuffle_ps(t[k+1], t[k+3], 0xEE);
      }
      for( int k = 0; k<4; k++ ) { r[k] = _mm256_permute2f128_ps(u[k], u[k+4], 0x20); r[k+4] = _mm256_permute2f128_ps(u[k], u[k+4], 0x31); }
      for( int k = 0; k<8; k++ ) { float* d = D+size_t(sl[f*8+k])*h+i0; _mm256_storeu_ps(d, _mm256_add_ps(_mm256_loadu_ps(d), r[k])); }
    }
  }
#else
  // without AVX2, the float products throughout (plain x86-64 builds did
  // not train the same model as AVX2 builds before either: no FMA)
  enum { INT_PRODUCTS = 0 };
  static void MVI(const int16_t*, int, int, const v16s*, v16f, v16f*, bool) {}
  static void OGI(float*, int, int, const v16s*, const v16s*, int, int, double) {}
  static v16f Gather(const float*, const int*) { return vs(0); }
  static void AddCols(const v16f*, int, const int*, float*) {}
#endif

  static INLINE float Dot(const float* a, const float* b, int k) {
#pragma clang fp contract(fast)
    v16f s = vs(0);
    int i = 0;
    for( ; i+16<=k; i += 16 ) s += ld(a+i)*ld(b+i);
    float r = hsum(s);
    for( ; i<k; i++ ) r += a[i]*b[i];
    return r;
  }

  // the coded bits of step t of group gi: their loss, and with train the
  // gradients of V, of the outputs y (dyl, by lane) and of the bank's gain
  double Nodes(int gi, uint t, const float* yl, const v16f& gain, bool train, float* dyl, v16f& dgain) {
#pragma clang fp contract(fast)
    const int e = o.e, gk = gi%nb;
    const float *V = P[NT_V].q.data(), *VB = P[NT_VB].q.data();
    const short* T = Tb().st;
    ALIGN(64) float xf[8*16], sb[8*16];
    byte lane[8*16], bit[8*16];
    int nd[8*16], k = 0;
    for( int l = 0; l<16; l++ ) {
      const uint b = uint(gi*16+l);
      if( t>=Len(b) ) continue;
      const uint i = b*cs+t, sy = d[i];
      for( int bt = 0; bt<8; bt++ ) {
        const int x = tree.id[(256|sy)>>(8-bt)];
        if( x<0 ) continue;
        nd[k] = x; lane[k] = byte(l); bit[k] = byte((sy>>(7-bt))&1);
        sb[k] = T[rec[size_t(i)*8+bt]>>4]*(1/256.f)*alpha;
        xf[k] = sb[k]*(1+gain[l])+(VB[x]+Dot(V+size_t(x)*e, yl+l*e, e));
        k++;
      }
    }
    for( int i = k; i%16; i++ ) xf[i] = 0;
    for( int i = 0; i<k; i += 16 ) { v16f& x = *(v16f*)(xf+i); x = vsig(vmin(vmax(x, vs(-12)), vs(12))); }
    double ls = 0, pr = 1;                       // their product: one log2 for many
    for( int i = 0; i<k; i++ ) { pr *= bit[i] ? xf[i] : 1-xf[i]; if( pr<1e-200 ) { ls -= log2(pr); pr = 1; } }
    ls -= log2(pr);
    if( !train ) return ls;
    float *gV = P[NT_V].g[gk].data(), *gVB = P[NT_VB].g[gk].data();
    for( int i = 0; i<k; i++ ) {
      const float er = xf[i]-bit[i];
      const float *v = V+size_t(nd[i])*e, *Y = yl+lane[i]*e;
      float *g = gV+size_t(nd[i])*e, *D = dyl+lane[i]*e;
      gVB[nd[i]] += er;
      for( int j = 0; j<e; j++ ) g[j] += er*Y[j];
      for( int j = 0; j<e; j++ ) D[j] += er*v[j];
      dgain[lane[i]] += er*sb[i];
    }
    return ls;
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
    const float *E = P[NT_E].q.data(), *Gv = P[NT_G].q.data();
    const float *ZB = P[NT_ZB].q.data(), *RB = P[NT_RB].q.data(), *CB = P[NT_CB].q.data();
    const float gb = P[NT_GB].q[0];
    const v16f one = vs(1), l8 = vs(-8), h8 = vs(8);
    ALIGN(64) float yl[16*NET_MAXE], dyl[16*NET_MAXE];
    v16f az[NET_MAXH], ar[NET_MAXH], ac[NET_MAXH], rh[NET_MAXH], y[NET_MAXE];
    // the integer products' steps (a group's matrices share theirs)
    const bool iq = qon && INT_PRODUCTS;
    const float sE = iq ? exp2f(P[NT_E].ls) : 1, sz = exp2f(P[NT_ZX].ls), sr = exp2f(P[NT_RX].ls), sc = exp2f(P[NT_CX].ls), so = exp2f(P[NT_O].ls);
    const float sa = ldexpf(1, -Bits(h));
    const v16f ah = vs(ldexpf(1, Bits(h)));
    v16s x2[NET_MAXE], r2[NET_MAXH], z2[NET_MAXH], c2[NET_MAXH];
    for( int t = 0; t<TT; t++ ) for( int l = 0; l<16; l++ ) {
      const uint lane = uint(gi*16+l), i = lane*cs+t0+t;
      q.sym[t*16+l] = t0+t>=Len(lane) || t0+t==0 ? sh.A : tree.sym[d[i-1]];
    }
    // With the integer products, E's side is by symbol: the window's distinct
    // symbols take a slot each, 16 slots a vector.  Forward, E's rows times
    // the X matrices are tables, once per slot instead of once per lane and
    // step (the same sums: a window of 512 bytes of text has about 100
    // symbols).  Backward, the gradients are summed by slot (D), then
    // multiplied by the X matrices (E's gradient) and by E's rows (theirs).
    int m = 0, M = 0, NB = 0;
    const int* slt = q.slot.data();
    float *TZ = 0, *TR = 0, *TC = 0;
    if( iq ) {
      int* fs = q.first.data();
      for( int k = 0; k<TT*16; k++ ) {
        const int s = q.sym[k];
        if( fs[s]<0 ) { fs[s] = m; q.us[m++] = s; }
        q.slot[k] = fs[s];
      }
      for( int k = 0; k<m; k++ ) fs[q.us[k]] = -1;
      NB = (m+15)/16; M = NB*16;
      const int16_t* Ek = P[NT_E].k.data();
      v16s* xs = q.xs.data();
      for( int b = 0; b<NB; b++ ) for( int p = 0; p<e/2; p++ ) {
        int32_t v[16];                           // E's integers as Pairs has them
        for( int l = 0; l<16; l++ ) { if( b*16+l<m ) memcpy(&v[l], Ek+size_t(q.us[b*16+l])*e+2*p, 4); else v[l] = 0; }
        memcpy(&xs[size_t(b)*e+2*p], v, 64);
      }
      TZ = q.tab.data(); TR = TZ+size_t(h)*M; TC = TR+size_t(h)*M;
      const int16_t* K[3] = {P[NT_ZX].k.data(), P[NT_RX].k.data(), P[NT_CX].k.data()};
      const float scl[3] = {sz*sE, sr*sE, sc*sE};
      float* Tg[3] = {TZ, TR, TC};
      for( int g = 0; g<3; g++ ) for( int b = 0; b<NB; b++ ) {
        MVI(K[g], h, e, &xs[size_t(b)*e], vs(scl[g]), az, false);
        for( int i = 0; i<h; i++ ) memcpy(Tg[g]+size_t(i)*M+b*16, &az[i], 64);
      }
      Pairs(q.h.data(), h, ah, q.h2.data());
    }
    for( int t = 0; t<TT; t++ ) {
      v16f *x = &q.x[size_t(t)*e], *hp = &q.h[size_t(t)*h], *hn = hp+h;
      v16s* h2 = &q.h2[size_t(t)*h];
      const int* st = slt+t*16;
      if( iq ) {
        for( int i = 0; i<h; i++ ) { az[i] = Gather(TZ+size_t(i)*M, st); ar[i] = Gather(TR+size_t(i)*M, st); }
        MVI(P[NT_ZH].k.data(), h, h, h2, vs(sz*sa), az, true);
        MVI(P[NT_RH].k.data(), h, h, h2, vs(sr*sa), ar, true);
      } else {
        for( int l = 0; l<16; l++ ) { const int s = q.sym[t*16+l]; for( int k = 0; k<e; k++ ) ((float*)x)[k*16+l] = E[size_t(s)*e+k]; }
        MV(P[NT_ZX].q.data(), h, e, x, az, false); MV(P[NT_ZH].q.data(), h, h, hp, az, true);
        MV(P[NT_RX].q.data(), h, e, x, ar, false); MV(P[NT_RH].q.data(), h, h, hp, ar, true);
      }
      v16f *z = &q.z[size_t(t)*h], *r = &q.r[size_t(t)*h], *c = &q.c[size_t(t)*h];
      for( int i = 0; i<h; i++ ) {
        z[i] = vsig(vmin(vmax(az[i]+ZB[i], l8), h8));
        r[i] = vsig(vmin(vmax(ar[i]+RB[i], l8), h8));
        rh[i] = r[i]*hp[i];
      }
      if( iq ) {
        Pairs(rh, h, ah, r2);
        for( int i = 0; i<h; i++ ) ac[i] = Gather(TC+size_t(i)*M, st);
        MVI(P[NT_CH].k.data(), h, h, r2, vs(sc*sa), ac, true);
      } else { MV(P[NT_CX].q.data(), h, e, x, ac, false); MV(P[NT_CH].q.data(), h, h, rh, ac, true); }
      for( int i = 0; i<h; i++ ) {
        c[i] = 2.0f*vsig(2.0f*vmin(vmax(ac[i]+CB[i], l8), h8))-1.0f;
        hn[i] = (1.0f-z[i])*hp[i]+z[i]*c[i];
      }
      if( iq ) { Pairs(hn, h, ah, h2+h); MVI(P[NT_O].k.data(), e, h, h2+h, vs(so*sa), y, false); }
      else MV(P[NT_O].q.data(), e, h, hn, y, false);
      v16f ga = vs(gb), dg = vs(0);
      for( int k = 0; k<h; k++ ) ga += hn[k]*Gv[k];
      const v16f gc = vmin(vmax(ga, vs(-1)), vs(4));
      for( int k = 0; k<e; k++ ) { const v16f v = vmin(vmax(y[k], l8), h8); for( int l = 0; l<16; l++ ) yl[l*e+k] = v[l]; }
      if( train ) memset(dyl, 0, sizeof(float)*16*e);
      gs.loss += Nodes(gi, t0+t, yl, gc, train, dyl, dg);
      if( !train ) continue;
      for( int k = 0; k<e; k++ ) {
        v16f v;
        for( int l = 0; l<16; l++ ) v[l] = dyl[l*e+k];
        q.dy[size_t(t)*e+k] = y[k]>l8 && y[k]<h8 ? v : vs(0);
      }
      // the gate's gradient: 1 inside its range, and at a clamp only what
      // leads back in, twice.  While the bank fades in, more of it helps and
      // the gate runs to the top; with no way back it held the bank at 5
      // times once it was in full
      q.dg[t] = ga>-1.0f && ga<4.0f ? dg : (ga>=4.0f ? dg>0.0f : dg<0.0f) ? dg : vs(0);
    }
    for( int i = 0; i<h; i++ ) gs.h[i] = q.h[size_t(TT)*h+i];     // (a window not the last is T long)
    if( !train ) return;
    // backward through the window
    const v16f sl = vsig(l8), su = vsig(h8);     // a clamped gate: no gradient
    v16f dh[NET_MAXH], dhn[NET_MAXH], drh[NET_MAXH], dx[NET_MAXE], bz[NET_MAXH], br[NET_MAXH], bc[NET_MAXH], bg = vs(0);
    for( int i = 0; i<h; i++ ) dhn[i] = bz[i] = br[i] = bc[i] = vs(0);
    const float* OT = P[NT_O].wt.data();
    float* gE = P[NT_E].g[gk].data();
    float *DZ = q.dsum.data(), *DR = DZ+size_t(M)*h, *DC = DR+size_t(M)*h;
    if( iq ) std::fill(DZ, DZ+3*size_t(M)*h, 0.f);
    for( int t = TT-1; t>=0; t-- ) {
      v16f *z = &q.z[size_t(t)*h], *r = &q.r[size_t(t)*h], *c = &q.c[size_t(t)*h];
      const v16f* hp = &q.h[size_t(t)*h];
      v16f iy, ic, iz, ir;
      if( iq ) {
        const v16f* dy = &q.dy[size_t(t)*e];
        Pairs(dy, e, LaneScale(dy, e, Bits(e), iy), x2);
        MVI(P[NT_O].kt.data(), h, e, x2, iy*so, dhn, true);
      } else MV(OT, h, e, &q.dy[size_t(t)*e], dhn, true);
      const v16f dg = q.dg[t];
      bg += dg;
      for( int k = 0; k<h; k++ ) {
        const v16f g = dhn[k]+dg*Gv[k], zk = z[k], ck = c[k], nz = one-zk;
        dh[k] = g*nz;
        z[k] = zk>sl && zk<su ? g*(ck-hp[k])*zk*nz : vs(0);
        c[k] = g*zk*(1.0f-ck*ck);
        bz[k] += z[k]; bc[k] += c[k];
      }
      if( iq ) { Pairs(c, h, LaneScale(c, h, Bits(h), ic), c2); MVI(P[NT_CH].kt.data(), h, h, c2, ic*sc, drh, false); }
      else MV(P[NT_CH].wt.data(), h, h, c, drh, false);
      v16f* pr = &q.pr[size_t(t)*OG_Q];
      for( int k = 0; k<h; k++ ) {
        const v16f rk = r[k], v = rk*hp[k];
        if( iq ) q.pr[size_t(t)*h+k] = v;
        else pr[size_t(k/OG_Q)*OG_Q*TT+k%OG_Q] = v;   // Pack's place
        r[k] = rk>sl && rk<su ? drh[k]*v*(1.0f-rk) : vs(0);
        dh[k] += drh[k]*rk;
        br[k] += r[k];
      }
      if( iq ) {
        Pairs(z, h, LaneScale(z, h, Bits(h), iz), z2); Pairs(r, h, LaneScale(r, h, Bits(h), ir), r2);
        MVI(P[NT_ZH].kt.data(), h, h, z2, iz*sz, dh, true); MVI(P[NT_RH].kt.data(), h, h, r2, ir*sr, dh, true);
        AddCols(z, h, slt+t*16, DZ); AddCols(r, h, slt+t*16, DR); AddCols(c, h, slt+t*16, DC);
      } else {
        MV(P[NT_ZH].wt.data(), h, h, z, dh, true);
        MV(P[NT_RH].wt.data(), h, h, r, dh, true);
        MV(P[NT_ZX].wt.data(), e, h, z, dx, false);
        MV(P[NT_RX].wt.data(), e, h, r, dx, true);
        MV(P[NT_CX].wt.data(), e, h, c, dx, true);
        for( int l = 0; l<16; l++ ) { float* ge = gE+size_t(q.sym[t*16+l])*e; for( int k = 0; k<e; k++ ) ge[k] += ((const float*)dx)[k*16+l]; }
      }
      for( int k = 0; k<h; k++ ) dhn[k] = dh[k];
    }
    auto grad = [&](int k) { return P[k].g[gk].data(); };
    if( iq ) {
      // the states at 2^-12 against each gradient at a power of 2 of its own
      // for the window, 2^(18 - log2 T) at most (an int32 sums 2 lanes of T
      // steps), and 2^14 (a short last window's went past 16 bits)
      const int GO = std::min(14, 18-Log2Up(2*TT));
      const float ao = 4096;
      v16s *ih = q.ih.data(), *ir2 = q.ir.data(), *ia = q.ia.data();
      PackI<OGI_Q>(q.h.data(), h, TT+1, ao, ih);
      PackI<OGI_Q>(q.pr.data(), h, TT, ao, ir2);
      float g = WinScale(q.z.data(), size_t(TT)*h, GO);
      PackI<OGI_P>(q.z.data(), h, TT, g, ia); OGI(grad(NT_ZH), h, h, ia, ih, TT, TT+1, 1/(ao*g));
      g = WinScale(q.r.data(), size_t(TT)*h, GO);
      PackI<OGI_P>(q.r.data(), h, TT, g, ia); OGI(grad(NT_RH), h, h, ia, ih, TT, TT+1, 1/(ao*g));
      g = WinScale(q.c.data(), size_t(TT)*h, GO);
      PackI<OGI_P>(q.c.data(), h, TT, g, ia); OGI(grad(NT_CH), h, h, ia, ir2, TT, TT, 1/(ao*g));
      // by slot: the sums and E's rows, 16 slots a vector; E's gradient
      // (each slot's sums times the X matrices, rounded as by lane); the X
      // matrices' (the sums against E's rows: OGI with the slots as lanes
      // and the vectors as steps)
      v16f *di = q.di.data(), *ei = q.ei.data();
      for( int k = 0; k<3; k++ ) for( int b = 0; b<NB; b++ ) for( int i = 0; i<h; i++ ) {
        v16f v;
        for( int l = 0; l<16; l++ ) v[l] = DZ[(size_t(k)*M+b*16+l)*h+i];
        di[(size_t(k)*NB+b)*h+i] = v;
      }
      for( int b = 0; b<NB; b++ ) for( int j = 0; j<e; j++ ) {
        v16f v;
        for( int l = 0; l<16; l++ ) v[l] = b*16+l<m ? E[size_t(q.us[b*16+l])*e+j] : 0.f;
        ei[size_t(b)*e+j] = v;
      }
      const int16_t* KT[3] = {P[NT_ZX].kt.data(), P[NT_RX].kt.data(), P[NT_CX].kt.data()};
      const float stp[3] = {sz, sr, sc};
      for( int b = 0; b<NB; b++ ) {
        for( int k = 0; k<3; k++ ) {
          const v16f* dk = di+(size_t(k)*NB+b)*h;
          v16f inv;
          Pairs(dk, h, LaneScale(dk, h, Bits(h), inv), z2);
          MVI(KT[k], e, h, z2, inv*stp[k], dx, k>0);
        }
        for( int l = 0; l<16 && b*16+l<m; l++ ) { float* ge = gE+size_t(q.us[b*16+l])*e; for( int k = 0; k<e; k++ ) ge[k] += ((const float*)dx)[k*16+l]; }
      }
      v16s *pd = q.pd.data(), *pe = q.pe.data();
      PackI<OGI_Q>(ei, e, NB, 1/sE, pe);
      const int GB = std::min(14, 18-Log2Up(2*NB));
      for( int k = 0; k<3; k++ ) {
        const v16f* dk = di+size_t(k)*NB*h;
        const float gd = WinScale(dk, size_t(NB)*h, GB);
        PackI<OGI_P>(dk, h, NB, gd, pd);
        OGI(grad(NT_ZX+k), h, e, pd, pe, NB, NB, sE/gd);
      }
      g = WinScale(q.dy.data(), size_t(TT)*e, GO);
      PackI<OGI_P>(q.dy.data(), e, TT, g, ia); OGI(grad(NT_O), e, h, ia, ih+OGI_Q, TT, TT+1, 1/(ao*g));    // the state after the step
      float* gG = grad(NT_G);
      for( int k = 0; k<h; k++ ) {
        v16f a = vs(0);
        for( int t = 0; t<TT; t++ ) a += q.dg[t]*q.h[size_t(t+1)*h+k];
        gG[k] += hsum(a);
      }
    } else {
      for( int k = h; k%OG_Q; k++ ) for( int t = 0; t<TT; t++ ) q.pr[size_t(k/OG_Q)*OG_Q*TT+size_t(t)*OG_Q+k%OG_Q] = vs(0);
      v16f *px = q.px.data(), *ph = q.ph.data(), *pa = q.pa.data();
      Pack<OG_Q>(q.x.data(), e, TT, px);
      Pack<OG_Q>(q.h.data(), h, TT+1, ph);
      Pack<OG_P>(q.z.data(), h, TT, pa); OG(grad(NT_ZX), h, e, pa, px, TT, TT); OG(grad(NT_ZH), h, h, pa, ph, TT, TT+1);
      Pack<OG_P>(q.r.data(), h, TT, pa); OG(grad(NT_RX), h, e, pa, px, TT, TT); OG(grad(NT_RH), h, h, pa, ph, TT, TT+1);
      Pack<OG_P>(q.c.data(), h, TT, pa); OG(grad(NT_CX), h, e, pa, px, TT, TT); OG(grad(NT_CH), h, h, pa, q.pr.data(), TT, TT);
      Pack<OG_P>(q.dy.data(), e, TT, pa); OG(grad(NT_O), e, h, pa, ph+OG_Q, TT, TT+1);    // the state after the step
      Pack<OG_P>(q.dg.data(), 1, TT, pa); OG(grad(NT_G), 1, h, pa, ph+OG_Q, TT, TT+1);
    }
    for( int k = 0; k<h; k++ ) { grad(NT_ZB)[k] += hsum(bz[k]); grad(NT_RB)[k] += hsum(br[k]); grad(NT_CB)[k] += hsum(bc[k]); }
    grad(NT_GB)[0] += hsum(bg);
  }

  // the code length of tensor k under the zero flag + geometric model, bits;
  // with grad, the rate gradient (per unit of lamt/nw) goes to gr and the
  // step's to gs
  double ModelBits(int gr_, float* const* gr = 0, double* gs = 0, float scale = 0) const {
    const int* mem = kStepGrp[gr_];
    const float s = exp2f(P[mem[0]].ls), is = 1/s;
    double N = 0;
    v16d s16 = {};
    v16i z16 = {};
    for( int m = 0; mem[m]>=0; m++ ) {
      const Ten& t = P[mem[m]];
      const size_t n = t.q.size();
      const float* q = t.q.data();
      N += double(n);
      size_t i = 0;
      for( ; i+16<=n; i += 16 ) { const v16f a = vabs(ld(q+i))*is; s16 += vd(a); z16 -= a<0.5f; }
      for( ; i<n; i++ ) { const float a = fabsf(q[i])*is; s16[i&15] += a; z16[i&15] += a<0.5f; }
    }
    const double sa = Lanes(s16);
    double z = 0;
    for( int l = 0; l<16; l++ ) z += z16[l];
    const double nz = std::max(1.0, N-z);
    const double th = 1-1/std::max(1.0001, sa/nz);
    const double pz = std::min(1-1e-4, std::max(1e-4, z/N));
    const double bits = -z*log2(pz)-nz*log2((1-pz)*0.5)-nz*log2(1-th)-(sa-nz)*log2(th);
    if( gr ) {
      const double slope = -log2(th);
      const double c1 = std::max(slope, log2(pz)-log2((1-pz)*0.5*(1-th)));
      const float c1f = float(c1), slf = float(slope);
      v16d g16 = {};
      for( int m = 0; mem[m]>=0; m++ ) {
        const Ten& t = P[mem[m]];
        float* G = gr[m];
        const float* w = t.w.data();
        const size_t n = t.w.size();
        size_t i = 0;
        for( ; i+16<=n; i += 16 ) {
          const v16f x = ld(w+i)*is, ax = vabs(x);
          const v16f sl = (ax<1.0f ? vs(c1f) : vs(slf))*scale;
          *(v16u*)(G+i) = ld(G+i)+(x>0.0f ? sl : -sl)*is;
          g16 -= vd(sl*ax*0.693147f);
        }
        for( ; i<n; i++ ) {
          const float x = w[i]*is;
          const float sl = (fabsf(x)<1 ? c1f : slf)*scale;
          G[i] += (x>0 ? sl : -sl)*is;
          g16[i&15] -= sl*fabsf(x)*0.693147f;
        }
      }
      *gs += Lanes(g16);
    }
    return bits;
  }
  double Model() const { double s = 0; for( int k = 0; k<NT_GRPS; k++ ) s += ModelBits(k); return s/8; }

  void Quantize(int k) {
    Ten& t = P[k];
    if( !qon ) t.q = t.w;
    else {
      const float s = exp2f(t.ls), is = 1/s;
      t.k.resize(t.w.size());
      for( size_t i = 0; i<t.w.size(); i++ ) {
        const float x = std::min(float(NET_QLIM), std::max(-float(NET_QLIM), nearbyintf(t.w[i]*is)));
        t.k[i] = int16_t(x); t.q[i] = x*s;
      }
    }
    if( Transposed(k) ) for( int i = 0; i<t.r; i++ ) for( int j = 0; j<t.c; j++ ) t.wt[size_t(j)*t.r+i] = t.q[size_t(i)*t.c+j];
    if( qon && Transposed(k) ) {
      t.kt.resize(t.k.size());
      for( int i = 0; i<t.r; i++ ) for( int j = 0; j<t.c; j++ ) t.kt[size_t(j)*t.r+i] = t.k[size_t(i)*t.c+j];
    }
  }
  void Quantize() { for( int k = 0; k<NT_N; k++ ) Quantize(k); }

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
      for( int gi = g0; gi<g1; gi++ ) {
        const float *x = gi<hr.x0 ? 0 : hr.xg[gi-hr.x0], *s = x ? x+hr.xoff[mem[m]] : P[mem[m]].g[gi%nb].data();
        for( size_t i = 0; i<N; i++ ) gv[m][i] += s[i];
      }
      gp[m] = gv[m].data();
    }
    Ten& L = P[mem[0]];
    double gs = 0;
    if( qon ) {
      const float s = exp2f(L.ls), is = 1/s;
      v16d g16 = {};
      for( int m = 0; mem[m]>=0; m++ ) {               // through the rounding
        const Ten& t = P[mem[m]];
        const float *g = gp[m], *q = t.q.data(), *w = t.w.data();
        const size_t n = t.w.size();
        size_t i = 0;
        for( ; i+16<=n; i += 16 ) g16 += vd(ld(g+i)*(ld(q+i)*is-ld(w+i)*is)*s*0.693147f);
        for( ; i<n; i++ ) g16[i&15] += g[i]*(q[i]*is-w[i]*is)*s*0.693147f;
      }
      gs = Lanes(g16);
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

  // the training loop on the host, as jobs for any threads (HostTrainBatch):
  // a step is the windows of its lane groups, then an update of each step
  // group.  HostNext, by one thread once the last job of a phase is done,
  // sets the next one up and returns its jobs; 0: trained
  struct HostRun {
    long it = 0, tot = 0;
    int w = 0, g0 = 0, g1 = 0;                  // the step's window and groups
    float lr = 0;
    bool upd = true, avg = false;               // in the updates; averaging the weights
    int ev = 0;                                 // 1, 2: evaluating the last weights, their average; 3: done
    double t0 = 0;
    int j0 = 0;                                 // the first group of the host's jobs
    // the step's groups from x0 on are the aide's: their gradients, and where
    // a tensor is in them.  slot: where an aide appears (TrainShare)
    int x0 = 1<<30;
    TrainAide* x = 0;
    std::atomic<TrainAide*>* slot = 0;
    std::vector<const float*> xg;
    const int* xoff = 0;
    AideSplit split;
    double ts = 0;                              // the step's begin
    long given = 0;                             // the lane groups' windows that aides did
  } hr;
  // the lane groups' windows of the last training loop, and a device's of them
  long Windows() const { return wins/ns*ng; }
  long DevWindows() const { return on_device ? Windows() : hr.given; }
  // -v: what a device did of the host's steps
  std::string Shared() const {
    if( on_device || !hr.given ) return "";
    char b[80];
    snprintf(b, sizeof(b), ", a device did %.0f%% of its lane groups", 100.0*double(hr.given)/double(std::max(1L, Windows())));
    return b;
  }
  // the windows of the groups up to g1 are through; false: but not the
  // aide's, which failed (the host does them, from hr.j0 on)
  bool AideIn(int g1) {
    if( hr.x0>=g1 ) return true;
    if( hr.x->Wait(*this) ) { if( !hr.ev ) hr.given += g1-hr.x0; return true; }
    hr.j0 = hr.x0; hr.x0 = 1<<30; hr.x = 0;
    return false;
  }
  int HostNext() {
    if( hr.ev ) return EvalNext();
    if( !hr.upd ) {
      if( !AideIn(hr.g1) ) return hr.g1-hr.j0;
      hr.upd = true;
      return NT_GRPS;
    }
    if( !hr.tot ) { Host(true); hr.tot = long(o.epochs)*nw*ns; Quantize(); }
    else { hr.it++; g_prog.Add(1); }
    const long per = long(nw)*ns, q = hr.it%per;
    wins = hr.it;
    if( hr.it && !q && EpochEnd(int(hr.it/per)-1, TakeLoss(), hr.t0) ) return 0;
    if( hr.it==hr.tot ) return EvalNext();
    const double fr = double(hr.it)/hr.tot;
    if( !qon && fr>=o.qf ) { StartQuant(); Quantize(); hr.split.Again(); }
    Schedule(fr);
    TrainAide* const x = hr.slot ? hr.slot->load(std::memory_order_acquire) : 0;
    if( x ) {
      const double t = wall();
      if( x!=hr.x ) hr.split.Start(nb);
      else if( hr.g1-hr.g0==nb ) hr.split.Took(t-hr.ts, t);
      hr.ts = t;
    }
    hr.x = x;
    hr.w = int(q/ns); hr.g0 = int(q%ns)*nb; hr.g1 = std::min(ng, hr.g0+nb);
    hr.lr = o.lr*LrScale(hr.it, fr); hr.avg = o.ema>0 && fr>0.8;
    hr.upd = false;
    hr.j0 = hr.g0; hr.x0 = 1<<30;
    const int m = hr.g1-hr.g0, n = x ? (hr.split.n*m+nb/2)/nb : 0;
    if( !n ) return m;
    hr.x0 = hr.g1-n;
    x->Go(*this, hr.w, hr.x0, n);
    return n<m ? m-n : HostNext();              // (all of them: on to the updates)
  }
  // after the training, the data's cost of the last weights and of their
  // average for Finish, as jobs of a group's windows each (Eval's sums, in
  // the same order): with the other networks' jobs, not one network after
  // another with all threads (enwik8 on 16 threads: 0.7 s each, 17 s in all)
  int EvalNext() {
    // an aide has the share of the groups that it had of a step's
    auto jobs = [&]() {
      TrainAide* const x = hr.slot ? hr.slot->load(std::memory_order_acquire) : 0;
      const int n = x && x==hr.x ? std::min(ng-1, ng*hr.split.best/nb) : 0;
      hr.j0 = 0; hr.x0 = ng-n;
      if( n ) x->Go(*this, -1, hr.x0, n);
      return ng-n;
    };
    if( hr.ev==0 ) { if( !qon ) StartQuant(); Quantize(); TakeLoss(); hr.ev = 1; return jobs(); }
    if( hr.ev<3 && !AideIn(ng) ) return ng-hr.j0;
    if( hr.ev==1 ) {
      dev_eval[0] = TakeLoss();
      if( o.ema>0 && !P[0].avg.empty() ) { for( auto& t : P ) std::swap(t.w, t.avg); Quantize(); hr.ev = 2; return jobs(); }
    } else if( hr.ev==2 ) { dev_eval[1] = TakeLoss(); for( auto& t : P ) std::swap(t.w, t.avg); Quantize(); }
    hr.ev = 3;
    return 0;
  }
  void HostJob(int k) {
    if( hr.ev ) { for( int w = 0; w<nw; w++ ) Window(hr.j0+k, w, false); return; }
    if( !hr.upd ) { Window(hr.j0+k, hr.w, true); return; }
    Update(k, hr.it, hr.lr, hr.g0, hr.g1);
    for( int m = 0; kStepGrp[k][m]>=0; m++ ) {
      Ten& t = P[kStepGrp[k][m]];
      if( hr.avg ) {
        if( t.avg.empty() ) t.avg = t.w;
        else for( size_t i = 0; i<t.w.size(); i++ ) t.avg[i] = o.ema*t.avg[i]+(1-o.ema)*t.w[i];
      }
      Quantize(kStepGrp[k][m]);
    }
  }
  // the windows still to train: what is left of the work
  long HostLeft() const { return (hr.tot-hr.it)*nb; }

  // after the training loop (the device's for a batch, or the host's) that
  // started at t0: the last weights or their average, whichever codes
  // smaller; returns the estimated segment cost in bytes (model + data)
  double Finish(double t0) {
    if( gave_up ) { train_s = wall()-t0; dbytes = give_up; mbytes = 0; return 2*give_up+1; }
    if( !qon ) StartQuant();                    // too few windows: the model is integers anyway
    // the data's cost of the weights: from the training loop (the device's,
    // or the host's queue), or a pass over the segment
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

// what the device's training loop asks and tells where others train the same
// networks (team.inc)
struct TrainWatch {
  virtual ~TrainWatch() {}
  virtual bool Enter() = 0;                      // its kernels are there, and it reads the segments from now on; false: too late
  virtual void Exit() = 0;                       // it does not any more
  virtual void Tick(long launches, long steps) = 0;   // what the device has done: launches, the slots' steps in them
  virtual bool At(int k, long it) = 0;           // slot k is at step it; false: another one trains it
  virtual void Won(int k) = 0;                   // it is trained
};
