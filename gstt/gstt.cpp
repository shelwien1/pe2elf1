// gstt - lossless compression with a GSTT network trained on, and stored
// with, every segment it codes ("compressed segment = model + coded data").
//
// Built on coder0: one translation unit, coder0's range coder and progress
// display, and its alphabet restriction.  There is no PPMD and no online
// adaptation: the decoder only runs inference with the stored, frozen,
// integer network.  See README.md.

#include "common.inc"
#include "progress.inc"
#include "vec.inc"
#include "rc.inc"
#include "net.inc"
#include "train.inc"
#include "intnet.inc"
#include "seg.inc"
#include "cm.inc"
#include "rnn.inc"
#include "ocl.inc"
#include "rnn_cl.inc"
#include "lcm.inc"
#include "x86.inc"

enum { MODE_RAW = 0, MODE_O0 = 1, MODE_NET = 2, MODE_RNN = 3, MODE_X86 = 16 };   // flag: x86.inc
static const char* const kModeName[4] = {"raw", "order-0", "network", "rnn"};
enum { CHUNK_MAX = 65535 };   // the largest coded chunk

struct Opt {
  std::vector<std::string> archs;
  TrainOpt t;
  SegOpt s;
  int threads = 0, pbits = -1, verify = 0, segment = 1, quiet = 0, verbose = 0;
  int device = -1;       // -d: the OpenCL device, or -1 for the host only
  uint csize = 0, min_net = 4096;
  double ratio = 8;      // a network must have this much data per raw byte
  double M = 0;
  CMOpt cm;
  int use_cm = 1;        // also try the adaptive stage (extension), keep the smaller
  int auto_arch = 0;     // no -a given: the architecture follows the segment size
  RnnOpt rnn;            // the recurrent net ("-a rnn")
  int rnn_auto_h = 1;    // no -H: the state size follows the segment size
  int lcm = 2;           // lane-shared adaptive models: 0 off, 1 on, 2 the smaller
  int x86 = 2;           // x86 branch transform: 0 off, 1 on, 2 detected
};

// -v: what the run did, printed at the end
struct Stats {
  int nseg[4] = {};
  size_t bytes[4] = {};
  int rnn_lanes = 0, rnn_shared = 0;
  size_t rnn_model = 0, rnn_data = 0;
  long dev_steps = 0, host_steps = 0;
  double train_s = 0, code_s = 0, shared_s = 0, verify_s = 0, decode_s = 0;
  int dev_infer = 0, host_infer = 0;   // segments whose network steps ran there
};
static Stats g_st;
static int g_verbose = 0;

// Without -a: the best measured setting for book1-sized segments, and a
// small network where that one could not pay for itself.
static const char* kArchLarge = "rnn";
static const char* kArchSmall = "4x4:q127";
static INLINE bool IsRnn(const std::string& a) { return a=="rnn"; }
static double RnnParams(const RnnOpt& o) { return 3.0*o.h*(o.e+o.h)+o.e*o.h+256.0*o.e; }
static std::vector<std::string> ArchsFor(const Opt& O, uint n) {
  if( !O.auto_arch ) return O.archs;
  return {n>=131072 ? kArchLarge : kArchSmall};
}

static double RawModelBytes(const NetCfg& c) {
  double b = 0;
  for( int l = 0; l<c.nl; l++ ) {
    const LayerCfg& L = c.L[l];
    for( int n = 0; n<L.N; n++ ) b += double(L.K)*L.G*L.a[n]*L.b[n]*3/8;
    if( L.bias ) b += L.outsz();
  }
  return b;
}

// the alphabet from its mask: al[0..na), ascending; returns na
static int AlphaFromMask(const byte* mask, byte* al) {
  int na = 0;
  for( int i = 0; i<256; i++ ) if( mask[i] ) al[na++] = byte(i);
  return na;
}
static void AlphaOf(const byte* d, uint n, byte* mask, byte* al, int& na) {
  memset(mask, 0, 256);
  for( uint i = 0; i<n; i++ ) mask[d[i]] = 1;
  na = AlphaFromMask(mask, al);
}

// What each position is coded with: start, frequency and total.
struct SymCode { uint lo, f, tot; };

// Codes the chunks [c*csize, (c+1)*csize) in parallel, each with its own
// range coder.  Returns false if a chunk does not fit its 2-byte length.
static bool CodeChunks(const std::vector<SymCode>& sc, uint csize, Pool& pool,
                       std::vector<std::vector<byte>>& ch) {
  const uint n = (uint)sc.size(), nc = NChunks(n, csize);
  ch.assign(nc, {});
  pool.Run(nc, [&](int c, int) {
    Rangecoder rc;
    rc.StartEncode(&ch[c]);
    const uint e = std::min(n, (c+1)*csize);
    for( uint i = c*csize; i<e; i++ ) rc.rc_Process(sc[i].lo, sc[i].f, sc[i].tot);
    rc.FinishEncode();
  });
  for( auto& c : ch ) if( c.size()>CHUNK_MAX ) return false;
  return true;
}
static void PutChunkData(Wr& w, const std::vector<std::vector<byte>>& ch) {
  for( auto& c : ch ) w.put(c);
}

// An adaptive bit of the header stream: P(0) in 1/SCALE, rate 1/(n+2) down
// to 1/32.
struct HBit {
  int p = SCALE/2, n = 0;
  int Code(Rangecoder& rc, int bit) {
    bit = (int)rc.rc_BProcess(uint(p), uint(bit));
    p += ((bit ? 0 : SCALE)-p)/(n+2);
    p = std::max(64, std::min(SCALE-64, p));
    if( n<30 ) n++;
    return bit;
  }
};
// codes mask[], or decodes into it: each bit in the context of the previous
// one and of the byte's range (controls, ASCII, the rest).  Text costs ~9
// bytes, a full alphabet 1.
static void CodeMask(Rangecoder& rc, byte* mask) {
  HBit m[6];
  for( int i = 0, prev = 0; i<256; i++ ) {
    const int r = i<32 ? 0 : i<128 ? 1 : 2;
    prev = mask[i] = byte(m[prev*3+r].Code(rc, mask[i]));
  }
}
// A segment's header: the smallest chunk length and the span as varints,
// then one range-coded stream:
// the mask, and each length uniform over the span (~8.4 bits a chunk on
// book1, against 16)
static void PutHdr(Wr& w, const byte* mask, const std::vector<std::vector<byte>>& ch) {
  uint lo = ch.empty() ? 0 : ~0u, hi = 0;
  for( auto& c : ch ) { lo = std::min(lo, uint(c.size())); hi = std::max(hi, uint(c.size())); }
  const uint span = hi-lo+1;
  std::vector<byte> st;
  byte m[256];
  memcpy(m, mask, 256);
  Rangecoder rc;
  rc.StartEncode(&st);
  CodeMask(rc, m);
  for( auto& c : ch ) rc.rc_Process(uint(c.size())-lo, 1, span);
  rc.FinishEncode();
  w.var(lo);
  w.var(span);
  w.var(st.size());
  w.put(st);
}
static std::vector<uint> GetHdr(Rd& r, uint nc, byte* mask, byte* al, int& na) {
  const qword lo = r.var(), span = r.var();
  if( !span || lo+span-1>CHUNK_MAX ) die("corrupt segment header");
  const size_t hl = r.var();
  const byte* p = r.take(hl);
  Rangecoder rc;
  rc.StartDecode(p, p+hl);
  memset(mask, 0, 256);
  CodeMask(rc, mask);
  na = AlphaFromMask(mask, al);
  std::vector<uint> len(nc);
  for( auto& l : len ) {
    const uint v = rc.rc_GetFreq(uint(span));
    if( v>=span ) die("corrupt segment header");
    rc.rc_Process(v, 1, uint(span));
    l = uint(lo)+v;
  }
  return len;
}
static std::vector<std::pair<const byte*, const byte*>> GetChunkData(Rd& r, const std::vector<uint>& len) {
  std::vector<std::pair<const byte*, const byte*>> v;
  for( uint l : len ) { const byte* p = r.take(l); v.push_back({p, p+l}); }
  return v;
}

// ---------------------------------------------------------------------------
// order-0 fallback: a static table over the alphabet, 15-bit frequencies
// ---------------------------------------------------------------------------
static bool EncodeO0(const byte* d, uint n, uint csize, Pool& pool, Wr& w, double* bits) {
  byte mask[256], al[256];
  int na;
  AlphaOf(d, n, mask, al, na);
  double cnt[256] = {};
  for( uint i = 0; i<n; i++ ) cnt[d[i]]++;
  uint f[256], cum[257] = {0};
  NormFreq(cnt, 256, 15, f);
  for( int i = 0; i<256; i++ ) cum[i+1] = cum[i]+f[i];
  std::vector<SymCode> sc(n);
  *bits = 0;
  for( uint i = 0; i<n; i++ ) {
    sc[i] = {cum[d[i]], f[d[i]], 1u<<15};
    *bits += CodeBits(f[d[i]], 1u<<15);
  }
  std::vector<std::vector<byte>> ch;
  while( !CodeChunks(sc, csize, pool, ch) ) csize = std::max(1u, csize/2);
  w.var(csize);
  PutHdr(w, mask, ch);
  for( int i = 0; i<na; i++ ) w.u16(f[al[i]]);
  PutChunkData(w, ch);
  return true;
}

static void DecodeO0(Rd& r, byte* out, uint n, Pool& pool) {
  byte mask[256], al[256];
  int na;
  const uint csize = (uint)r.var();
  if( !csize ) die("corrupt chunk size");
  const std::vector<uint> len = GetHdr(r, NChunks(n, csize), mask, al, na);
  uint f[256], cum[257] = {0};
  for( int i = 0; i<na; i++ ) { f[i] = r.u16(); cum[i+1] = cum[i]+f[i]; }
  if( na==0 || cum[na]!=(1u<<15) ) die("corrupt order-0 table");
  auto ch = GetChunkData(r, len);
  pool.Run((int)ch.size(), [&](int c, int) {
    Rangecoder rc;
    rc.StartDecode(ch[c].first, ch[c].second);
    const uint e = std::min(n, (c+1)*csize);
    for( uint i = c*csize; i<e; i++ ) {
      uint v = rc.rc_GetFreq(1u<<15);
      int s = 0;
      while( s<na-1 && cum[s+1]<=v ) s++;
      rc.rc_Process(cum[s], f[s], 1u<<15);
      out[i] = al[s];
    }
  });
}

// ---------------------------------------------------------------------------
// network mode
// ---------------------------------------------------------------------------
struct InferBufs {
  AVec<v16f> X;
  AVec<v16i> z;
  IntScratch s;
  void Init(int maxsz) { X.resize(NIN); z.resize(NSYM); s.Init(maxsz); }
};

// Runs the frozen network over every position of the segment (any order:
// the inputs are all known) and records what each byte is coded with.
static double InferAll(const IntNet& I, const SegCtx& C, const byte* mask,
                       Pool& pool, std::vector<SymCode>& sc) {
  byte al[256];
  const int na = AlphaFromMask(mask, al);
  std::vector<InferBufs> B(pool.n_threads);
  for( auto& b : B ) b.Init(I.maxsz);
  sc.resize(C.n);
  const uint nv = (C.n+LANES-1)/LANES, per = 32;
  std::vector<double> bits(pool.n_threads, 0.0);
  pool.Run((nv+per-1)/per, [&](int job, int t) {
    InferBufs& b = B[t];
    uint f[256];
    for( uint v = job*per; v<std::min(nv, (job+1)*per); v++ ) {
      const uint i0 = v*LANES;
      const int nl = (int)std::min<uint>(LANES, C.n-i0);
      b.X.zero();
      for( int j = 0; j<nl; j++ )
        PutInput(C.d, i0+j, C.hs[i0+j], C.pos[i0+j], C.pbits, (float*)b.X.data(), j);
      I.Forward(b.X.data(), b.z.data(), b.s);
      for( int j = 0; j<nl; j++ ) {
        const uint tot = LogitFreqs((const int*)b.z.data()+j, al, na, f);
        const byte c = C.d[i0+j];
        uint lo = 0;
        int k = 0;
        while( al[k]!=c ) lo += f[k++];
        sc[i0+j] = {lo, f[k], tot};
        bits[t] += CodeBits(f[k], tot);
      }
    }
  });
  double tb = 0;
  for( double x : bits ) tb += x;
  return tb;
}

// Network-mode chunks with the adaptive stage: every chunk its own CM and
// range coder, the network run on 16 consecutive positions at a time.
static bool CodeChunksCM(const IntNet& I, const SegCtx& C, const byte* mask,
                         uint csize, const CMOpt& co, Pool& pool,
                         std::vector<std::vector<byte>>& ch) {
  byte al[256];
  const int na = AlphaFromMask(mask, al);
  const uint n = C.n, nc = NChunks(n, csize);
  ch.assign(nc, {});
  std::vector<InferBufs> B(pool.n_threads);
  for( auto& b : B ) b.Init(I.maxsz);
  pool.Run((int)nc, [&](int c, int t) {
    InferBufs& b = B[t];
    std::unique_ptr<CM> cm(new CM);
    cm->Init(co, csize);
    Rangecoder rc;
    rc.StartEncode(&ch[c]);
    uint f[256], F[256] = {};
    const uint s0 = c*csize, s1 = std::min(n, s0+csize);
    for( uint i0 = s0; i0<s1; i0 += LANES ) {
      const int nl = (int)std::min<uint>(LANES, s1-i0);
      b.X.zero();
      for( int j = 0; j<nl; j++ )
        PutInput(C.d, i0+j, C.hs[i0+j], C.pos[i0+j], C.pbits, (float*)b.X.data(), j);
      I.Forward(b.X.data(), b.z.data(), b.s);
      for( int j = 0; j<nl; j++ ) {
        LogitFreqs((const int*)b.z.data()+j, al, na, f);
        for( int k = 0; k<na; k++ ) F[al[k]] = f[k];
        cm->Code(rc, F, C.d[i0+j], 0);
      }
    }
    rc.FinishEncode();
  });
  for( auto& c : ch ) if( c.size()>CHUNK_MAX ) return false;
  return true;
}

static void DecodeNet(Rd& r, byte* out, uint n, const std::vector<uint>& runs,
                      Pool& pool) {
  byte mask[256], al[256];
  int na;
  const uint csize = (uint)r.var();
  if( !csize ) die("corrupt segment header");
  const std::vector<uint> len = GetHdr(r, NChunks(n, csize), mask, al, na);
  const int pbits = r.u8();
  if( na<1 ) die("corrupt alphabet");
  if( pbits>NIN/2 ) die("corrupt segment header");
  const int stage = r.u8();
  CMOpt co;
  if( stage>1 ) die("corrupt segment header");
  if( stage ) { co.lr = r.u8(); co.limit = (int)r.var(); co.hbits = r.u8(); }
  if( co.limit>1023 || co.hbits>24 ) die("corrupt segment header");
  IntNet I;
  if( !I.Read(r) ) die("corrupt model");
  auto ch = GetChunkData(r, len);
  SegCtx C;
  C.Build(out, n, runs, csize, pbits);
  // chunks run in lockstep, one per SIMD lane, as many lanes per group as
  // spreads them over the threads (the format does not depend on it)
  const int nc = (int)ch.size();
  const int lp = std::max(1, std::min(LANES, (nc+pool.n_threads-1)/pool.n_threads));
  const int ng = (nc+lp-1)/lp;
  std::vector<InferBufs> B(pool.n_threads);
  for( auto& b : B ) b.Init(I.maxsz);
  Progress prog;
  prog.Init(csize);
  pool.Run(ng, [&](int g, int t) {
    InferBufs& b = B[t];
    Rangecoder rc[LANES];
    std::unique_ptr<CM> cm[LANES];
    int nl = std::min(lp, nc-g*lp);
    for( int j = 0; j<nl; j++ ) {
      rc[j].StartDecode(ch[g*lp+j].first, ch[g*lp+j].second);
      if( stage ) { cm[j].reset(new CM); cm[j]->Init(co, csize); }
    }
    uint f[256], F[256] = {};
    for( uint s = 0; s<csize; s++ ) {
      if( t==0 && g==0 && (s&prog.mask)==0 ) prog.Tick(s);
      b.X.zero();
      int act = 0;
      for( int j = 0; j<nl; j++ ) {
        const uint i = (g*lp+j)*csize+s;
        if( i>=n ) continue;
        PutInput(out, i, C.hs[i], C.pos[i], pbits, (float*)b.X.data(), j);
        act++;
      }
      if( !act ) break;
      I.Forward(b.X.data(), b.z.data(), b.s);
      for( int j = 0; j<nl; j++ ) {
        const uint i = (g*lp+j)*csize+s;
        if( i>=n ) continue;
        const uint tot = LogitFreqs((const int*)b.z.data()+j, al, na, f);
        if( stage ) {
          for( int k = 0; k<na; k++ ) F[al[k]] = f[k];
          out[i] = byte(cm[j]->Code(rc[j], F, 0, 1));
          continue;
        }
        out[i] = al[DecodeSym(rc[j], f, na, tot)];
      }
    }
  });
  if( !pool.n_threads ) prog.Done(csize);
}

// 64 chunks (lanes) where they stay >= 4 KiB; a chunk's coded size must fit
// 2 bytes, judged at order-0
static uint AutoChunk(uint n, double o0bpc, uint user) {
  if( user ) return user;
  uint c = std::max<uint>(4096, (n+63)/64);
  uint cap = uint(60000.0*8/std::max(1.0, o0bpc));
  return std::max<uint>(256, std::min(c, cap));
}

// With the adaptive stage chunks are as long as the 2-byte length allows
// (the CM learns over a chunk): equal chunks of at most ~62000 coded bytes
// at the given bits per byte, at least 4 of them when the segment is long
// enough for 32 KiB chunks, so that decoding still has threads to use.
static uint AutoChunkCM(uint n, double bpc, uint user) {
  if( user ) return user;
  const uint cap = std::max<uint>(4096, uint(62000.0*8/std::max(0.5, bpc)));
  uint nc = (n+cap-1)/cap;
  if( nc<4 ) nc = std::max<uint>(nc, std::min<uint>(4, n/32768));
  if( nc<1 ) nc = 1;
  return (n+nc-1)/nc;
}

// Trains and codes one segment in network mode; returns the payload size.
static bool EncodeNet(const byte* d, uint n, const std::vector<uint>& runs,
                      const NetCfg& cfg, Opt& O, Pool& pool, double o0bits,
                      Wr& w) {
  byte mask[256], al[256];
  int na;
  AlphaOf(d, n, mask, al, na);
  // with the adaptive stage on, the chunks are long; the network trains
  // with the history restarting where it will at coding time.  A network
  // codes at well under order-0; 3/4 of it is the guess.
  uint csize = O.use_cm ? AutoChunkCM(n, 0.75*o0bits/n, O.csize)
                        : AutoChunk(n, o0bits/n, O.csize);
  SegCtx C;
  C.Build(d, n, runs, csize, O.pbits);
  Model M;
  if( !M.Build(cfg) ) die("bad architecture %s", ArchName(cfg).c_str());
  M.Init(O.t.seed);
  M.quant = O.t.quant;
  M.ste = O.t.ste;
  M.clamp = O.t.clamp;
  for( int i = 0; i<256; i++ ) M.alpha[i] = mask[i];
  if( O.verbose )
    fprintf(stderr, "  %s: %d terms, %d weights, %.0f B raw, chunks of %u, %d position bits\n",
            ArchName(cfg).c_str(), M.Terms(), M.nw, RawModelBytes(cfg), csize, C.pbits);
  TrainOpt to = O.t;
  to.verbose = O.quiet ? 0 : (O.verbose ? std::max(1, O.t.verbose) : O.t.verbose);
  Trainer tr(M, C, to, pool);
  const double t0 = wall();
  const double est = tr.Train(o0bits);
  if( est>=1e30 ) return false;
  IntNet I0, I;
  Export(M, I0);
  Wr mw;
  I0.Write(mw);
  Rd mr(mw.b.data(), mw.b.data()+mw.b.size());
  if( !I.Read(mr) ) {
    // e.g. a linear grid whose products outgrow the exact 2^24 range
    if( O.verbose ) fprintf(stderr, "  %s: the exported model fails its range checks, skipped\n", ArchName(cfg).c_str());
    return false;
  }
  std::vector<SymCode> sc;
  std::vector<std::vector<byte>> ch, chc;
  double bits;
  for(;;) {
    bits = InferAll(I, C, mask, pool, sc);
    if( CodeChunks(sc, csize, pool, ch) ) break;
    csize = std::max(256u, csize/2);
    C.Build(d, n, runs, csize, C.pbits);
  }
  size_t cs = 0, csc = 0;
  for( auto& c : ch ) cs += c.size()+2;
  int stage = 0;
  CMOpt co = O.cm;
  if( O.use_cm ) {
    if( !co.hbits ) co.hbits = CMHashBits(csize);
    while( !CodeChunksCM(I, C, mask, csize, co, pool, chc) ) {
      // cannot happen with the static chunks fitting, but stay safe
      csize = std::max(256u, csize/2);
      C.Build(d, n, runs, csize, C.pbits);
      co.hbits = O.cm.hbits ? O.cm.hbits : CMHashBits(csize);
      bits = InferAll(I, C, mask, pool, sc);
      CodeChunks(sc, csize, pool, ch);
      cs = 0;
      for( auto& c : ch ) cs += c.size()+2;
    }
    for( auto& c : chc ) csc += c.size()+2;
    if( csc<cs ) { stage = 1; ch.swap(chc); }
  }
  w.var(csize);
  PutHdr(w, mask, ch);
  w.u8(C.pbits);
  w.u8(stage);
  if( stage ) { w.u8(co.lr); w.var(co.limit); w.u8(co.hbits); }
  w.put(mw.b);
  PutChunkData(w, ch);
  if( O.verbose ) {
    fprintf(stderr, "  trained in %.0fs: estimate %.0f B; %zu B model + data %zu B (%.4f bpc, %.0f B ideal) static",
            wall()-t0, est/8, mw.b.size(), cs, cs*8.0/n, bits/8);
    if( O.use_cm ) fprintf(stderr, ", %zu B (%.4f bpc) adaptive", csc, csc*8.0/n);
    fprintf(stderr, "; %zu chunks of %u\n", ch.size(), csize);
  }
  return true;
}

// ---------------------------------------------------------------------------
// recurrent mode (PLAN.md): one lane per chunk, every lane from the stored
// initial state, so lanes code and decode independently, on all threads
// ---------------------------------------------------------------------------
static void RnnCodeLane(const RnnInt& I, const byte* d, uint s0, uint s1, const byte* idx,
                        std::vector<byte>& out, double& bits) {
  Rangecoder rc;
  rc.StartEncode(&out);
  int hs[RNN_MAXH], lg[256];
  uint f[256];
  const int na = I.c.A;
  I.Start(hs);
  int s = na;
  bits = 0;
  for( uint i = s0; i<s1; i++ ) {
    I.Step(hs, s, lg);
    const uint tot = RnnFreqs(lg, na, f);
    const int k = idx[d[i]];
    uint lo = 0;
    for( int j = 0; j<k; j++ ) lo += f[j];
    rc.rc_Process(lo, f[k], tot);
    bits += CodeBits(f[k], tot);
    s = k;
  }
  rc.FinishEncode();
}

// the shared models' context sets to try on a segment (lcm.inc)
static std::vector<int> LcmConfigs() {
  std::vector<int> r;
  if( const char* e = getenv("GSTT_LCM_CFG") ) {   // development: a list, e.g. 0,1,5
    for( const char* p = e; *p; ) {
      const int c = atoi(p);
      if( c>=0 && c<LCM_CFGS ) r.push_back(c);
      while( *p && *p!=',' ) p++;
      if( *p ) p++;
    }
    if( !r.empty() ) return r;
  }
  r.push_back(13);   // text contexts, third weight set, order-2 APM
  r.push_back(15);   // and the sparse ones (binary data)
  return r;
}

static bool EncodeRnn(const byte* d, uint n, Opt& O, Pool& pool, double o0bits, Wr& w) {
  byte mask[256], al[256], idx[256] = {};
  int na;
  AlphaOf(d, n, mask, al, na);
  for( int i = 0; i<na; i++ ) idx[al[i]] = byte(i);
  const uint csize = std::min(n, AutoChunk(n, o0bits/n, O.csize));
  RnnOpt ro = O.rnn;
  // a larger state pays for itself from about 0.5 MB (book1, wcc386: h96
  // beats h80 by 0.2-2%; h112 loses again on book1)
  if( O.rnn_auto_h && n>=500000 ) ro.h = 96;
  // development: GSTT_ADAMW=wd[,mask][,NAME=wd...] sets the decoupled
  // weight decay (RnnOpt; GSTT_ADAMW=0 is plain Adam).  NAME is a tensor
  // (E ZX RX CX ZH RH CH O ZB RB CB OB S0) or a group: X = ZX RX CX,
  // H = ZH RH CH, B = ZB RB CB OB.
  if( const char* wv = getenv("GSTT_ADAMW") ) {
    static const char* names[RT_N] = {"E", "ZX", "RX", "CX", "ZH", "RH", "CH", "O", "ZB", "RB", "CB", "OB", "S0"};
    int used = 0;
    if( sscanf(wv, "%f%n", &ro.wd, &used)<1 ) die("GSTT_ADAMW: want wd[,mask][,NAME=wd...]");
    for( const char* p = wv+used; *p==','; ) {
      p++;
      char nm[4] = {};
      float v = 0;
      int mask = 0;
      if( sscanf(p, "%3[A-Z0-9]=%f%n", nm, &v, &used)==2 && isalpha(byte(nm[0])) ) {
        const std::string n = nm;
        int hit = 0;
        for( int k = 0; k<RT_N; k++ ) {
          const bool g = (n=="X" && k>=RT_ZX && k<=RT_CX) || (n=="H" && k>=RT_ZH && k<=RT_CH) ||
                         (n=="B" && k>=RT_ZB && k<=RT_OB);
          if( g || n==names[k] ) { ro.wdt[k] = v; hit++; }
        }
        if( !hit ) die("GSTT_ADAMW: unknown tensor '%s'", nm);
      } else if( sscanf(p, "%i%n", &mask, &used)==1 ) ro.wdm = mask;
      else die("GSTT_ADAMW: want wd[,mask][,NAME=wd...]");
      p += used;
    }
  }
  // development: GSTT_NEWTON=1 or GSTT_NEWTON=key=value,... trains the
  // weights with coder0's ParamUpdater: nw, inc, smax, md, mr, dc, rc, r0
  // (RnnOpt)
  if( const char* nv = getenv("GSTT_NEWTON") ) {
    ro.newton = 1;
    for( const char* p = nv; *p; ) {
      char k[8] = {};
      double v = 0;
      int used = 0;
      if( sscanf(p, "%7[a-z0-9]=%lf%n", k, &v, &used)<2 ) break;
      const std::string key = k;
      if( key=="nw" ) ro.nw = float(v); else if( key=="inc" ) ro.inc = float(v);
      else if( key=="smax" ) ro.smax = float(v); else if( key=="md" ) ro.mD = float(v);
      else if( key=="mr" ) ro.mR = float(v); else if( key=="dc" ) ro.dclip = float(v);
      else if( key=="rc" ) ro.rclip = float(v); else if( key=="r0" ) ro.r0 = float(v);
      else die("GSTT_NEWTON: unknown knob '%s'", k);
      p += used;
      if( *p==',' ) p++;
    }
  }
  RnnCfg cfg;
  cfg.A = na; cfg.e = ro.e; cfg.h = ro.h;
  ro.verbose = O.quiet ? 0 : (O.verbose ? 2 : 1);
  RnnTrainer tr(pool);
  tr.Setup(cfg, ro, d, n, idx, csize);
  if( Ocl() ) tr.dev.reset(RnnMakeTrainDev(tr));
  if( O.verbose )
    fprintf(stderr, "  rnn h%d e%d: %d parameters, %d lanes of %u, %d epochs of %d steps, training on the %s\n",
            cfg.h, cfg.e, tr.NP, tr.lanes, csize, ro.epochs, tr.nT, tr.dev ? "device" : "host");
  const double t0 = wall();
  // development: GSTT_MODEL_CACHE=dir keeps trained models, keyed by the
  // segment and the training options, to iterate on what follows training
  std::string cpath;
  if( const char* cd = getenv("GSTT_MODEL_CACHE") ) {
    char k[160];
    const char* nv = getenv("GSTT_NEWTON");
    float wde[RT_N];
    for( int t = 0; t<RT_N; t++ ) wde[t] = ro.Wd(t);
    snprintf(k, sizeof(k), "/rnn_%08x_%u_%u_%d_%d_%d_%d_%g_%g_%g_%llu_%08x_%08x.m", Checksum(d, n), n, csize, cfg.h, cfg.e,
             ro.T, ro.epochs, double(ro.lr), ro.lam, double(ro.ema), (unsigned long long)ro.seed,
             nv ? Checksum((const byte*)nv, uint(strlen(nv)))^1u : 0u, Checksum((const byte*)wde, sizeof(wde)));
    cpath = std::string(cd)+k;
  }
  Wr mw;
  double est = 0;
  if( !cpath.empty() ) {
    if( FILE* f = fopen(cpath.c_str(), "rb") ) {
      byte b[1<<16];
      size_t k;
      while( (k = fread(b, 1, sizeof(b), f))>0 ) mw.put(b, k);
      fclose(f);
      if( mw.b.size()>8 ) {
        memcpy(&est, mw.b.data(), 8);
        mw.b.erase(mw.b.begin(), mw.b.begin()+8);
        if( O.verbose ) fprintf(stderr, "  rnn: model from %s\n", cpath.c_str());
      } else mw.b.clear();
    }
  }
  std::vector<int> cfgs = LcmConfigs();         // the calibration's context sets
  if( mw.b.empty() ) {
    if( !O.quiet ) {
      // the estimate's calibration: the segment coded as below, with the
      // shared models (every context set the first time, then the better)
      // or else the independent lanes
      tr.calib = [&](double& seg, double& data) {
        RnnInt Ie, Ic;                           // the model as the decoder reads it
        tr.Export(Ie);
        Wr mc;
        Ie.Write(mc);
        Rd rd(mc.b.data(), mc.b.data()+mc.b.size());
        if( !Ic.Read(rd, na) ) return false;
        const int lanes = (int)NChunks(n, csize);
        std::vector<std::vector<byte>> best;
        size_t bs = size_t(1)<<40;               // none yet
        int bc = -1, fl = 0;
        auto keep = [&](std::vector<std::vector<byte>>& c, int cfg, int f) {
          size_t s = 0;
          for( auto& x : c ) s += x.size()>CHUNK_MAX ? (size_t(1)<<40) : x.size();
          if( s<bs ) { bs = s; best.swap(c); bc = cfg; fl = f; }
        };
        if( O.lcm )
          for( int cfg : cfgs ) {
            std::vector<std::vector<byte>> c(lanes);
            std::vector<Rangecoder> rc(lanes);
            for( int b = 0; b<lanes; b++ ) rc[b].StartEncode(&c[b]);
            if( !RnnLockstep(Ic, const_cast<byte*>(d), n, csize, al, idx, rc, pool, 0, cfg) ) return false;
            for( auto& r : rc ) r.FinishEncode();
            keep(c, cfg, 1|cfg<<1);
          }
        else {
          std::vector<std::vector<byte>> c(lanes);
          std::vector<double> b0(lanes);
          pool.Run(lanes, [&](int b, int) { RnnCodeLane(Ic, d, b*csize, std::min<uint>(n, (b+1)*csize), idx, c[b], b0[b]); });
          keep(c, -1, 0);
        }
        if( bs>=(size_t(1)<<40) ) return false;
        if( bc>=0 ) cfgs.assign(1, bc);
        Wr sw;
        sw.var(csize);
        PutHdr(sw, mask, best);
        sw.u8(byte(fl));
        sw.put(mc.b);
        PutChunkData(sw, best);
        seg = double(sw.b.size());
        data = double(bs);
        return true;
      };
    }
    est = tr.Train("rnn");
    g_st.train_s += tr.train_s;
    g_st.dev_steps += tr.dev_steps;
    g_st.host_steps += tr.host_steps;
    tr.dev.reset();
    if( est>=1e30 ) { if( O.verbose ) fprintf(stderr, "  rnn: training diverged\n"); return false; }
    RnnInt I0;
    tr.Export(I0);
    I0.Write(mw);
    if( !cpath.empty() )
      if( FILE* f = fopen(cpath.c_str(), "wb") ) { fwrite(&est, 8, 1, f); fwrite(mw.b.data(), 1, mw.b.size(), f); fclose(f); }
  }
  tr.dev.reset();
  RnnInt I;
  Rd mr(mw.b.data(), mw.b.data()+mw.b.size());
  if( !I.Read(mr, na) ) { if( O.verbose ) fprintf(stderr, "  rnn: the model does not read back\n"); return false; }
  const int lanes = (int)NChunks(n, csize);
  std::vector<std::vector<byte>> ch(lanes), ch2;
  std::vector<double> lb(lanes);
  auto total = [&](const std::vector<std::vector<byte>>& c) {
    size_t s = 0;
    for( auto& x : c ) s += x.size()>CHUNK_MAX ? (size_t(1)<<40) : x.size()+2;
    return s;
  };
  double bits = 0;
  int on_dev = 0;
  if( O.lcm!=1 ) {
    // independent lanes: the network's codes for every byte (on the
    // device if there is one), then one range coder per lane
    const double t1 = wall();
    std::vector<uint> res;
    if( Ocl() && RnnDevCodes(I, tr.seqidx.data(), n, csize, res) ) {
      on_dev = 1;
      pool.Run(lanes, [&](int b, int) {
        Rangecoder rc;
        rc.StartEncode(&ch[b]);
        lb[b] = 0;
        const size_t e = std::min<size_t>(n, size_t(b+1)*csize);
        for( size_t i = size_t(b)*csize; i<e; i++ ) {
          rc.rc_Process(res[i*3], res[i*3+1], res[i*3+2]);
          lb[b] += CodeBits(res[i*3+1], res[i*3+2]);
        }
        rc.FinishEncode();
      });
    } else
      pool.Run(lanes, [&](int b, int) {
        RnnCodeLane(I, d, b*csize, std::min<uint>(n, (b+1)*csize), idx, ch[b], lb[b]);
      });
    for( double x : lb ) bits += x;
    g_st.code_s += wall()-t1;
  }
  size_t cs = O.lcm!=1 ? total(ch) : (size_t(1)<<40);
  int flags = 0;
  if( O.lcm ) {
    for( int cfg : LcmConfigs() ) {
      const double t1 = wall();
      std::vector<Rangecoder> rc;
      for( int pass = 0; pass<2; pass++ ) {   // a second pass only if the device failed
        ch2.assign(lanes, std::vector<byte>());
        rc.assign(lanes, Rangecoder());
        for( int b = 0; b<lanes; b++ ) rc[b].StartEncode(&ch2[b]);
        const int dv = Ocl() ? 1 : 0;
        if( RnnLockstep(I, const_cast<byte*>(d), n, csize, al, idx, rc, pool, 0, cfg) ) { on_dev |= dv; break; }
      }
      for( auto& r : rc ) r.FinishEncode();
      const size_t cs2 = total(ch2);
      g_st.shared_s += wall()-t1;
      if( O.verbose && cs2<(size_t(1)<<40) )
        fprintf(stderr, "  shared adaptive models, context set %d: data %zu B (%.4f bpc), %.1fs\n", cfg, cs2, cs2*8.0/n, wall()-t1);
      if( cs2<cs ) { cs = cs2; ch.swap(ch2); flags = 1|cfg<<1; }
    }
  }
  if( cs>=(size_t(1)<<40) ) { if( O.verbose ) fprintf(stderr, "  rnn: a lane does not fit its 2-byte length\n"); return false; }
  const size_t w0 = w.b.size();
  w.var(csize);
  PutHdr(w, mask, ch);
  w.u8(byte(flags));
  w.put(mw.b);
  PutChunkData(w, ch);
  g_st.rnn_lanes += lanes;
  g_st.rnn_shared += flags&1;
  g_st.rnn_model += mw.b.size();
  g_st.rnn_data += cs;
  (on_dev ? g_st.dev_infer : g_st.host_infer)++;
  if( O.verbose )
    fprintf(stderr, "  trained in %.0fs: estimate %.0f B, coded %zu B; %zu B model + data %zu B (%.4f bpc, %.0f B ideal), %d lanes\n",
            wall()-t0, tr.est_bytes>0 ? tr.est_bytes : est/8, w.b.size()-w0, mw.b.size(), cs, cs*8.0/n, bits/8, lanes);
  return true;
}

// one step of every lane on the device, the range decoders on the host;
// false: the device failed
static bool DecodeRnnDev(const RnnInt& I, const std::vector<std::pair<const byte*, const byte*>>& ch,
                         byte* out, uint n, uint csize, const byte* al, Pool& pool) {
  std::unique_ptr<RnnClInt> dev(RnnMakeIntDev(I, n, csize));
  if( !dev ) return false;
  const int lanes = (int)ch.size(), na = I.c.A;
  std::vector<Rangecoder> rc(lanes);
  for( int b = 0; b<lanes; b++ ) rc[b].StartDecode(ch[b].first, ch[b].second);
  std::vector<int> prev(lanes, na);
  std::vector<uint> fq(size_t(lanes)*na);
  const int nj = std::min(lanes, pool.n_threads);
  for( uint t = 0, steps = std::min(csize, n); t<steps; t++ ) {
    if( !dev->Step(prev.data(), t==0, fq.data()) ) return false;
    pool.Run(nj, [&](int j, int) {
      for( int b = j; b<lanes; b += nj ) {
        const size_t i = size_t(b)*csize+t;
        if( i>=n ) continue;
        const uint* f = &fq[size_t(b)*na];
        uint tot = 0;
        for( int k = 0; k<na; k++ ) tot += f[k];
        const int k = DecodeSym(rc[b], f, na, tot);
        out[i] = al[k];
        prev[b] = k;
      }
    });
  }
  return true;
}

static void DecodeRnn(Rd& r, byte* out, uint n, Pool& pool) {
  byte mask[256], al[256];
  int na;
  const uint csize = (uint)r.var();
  if( !csize ) die("corrupt segment header");
  const std::vector<uint> len = GetHdr(r, NChunks(n, csize), mask, al, na);
  if( na<1 ) die("corrupt alphabet");
  const int flags = r.u8();
  if( (flags>>1)>=LCM_CFGS || (flags>1 && !(flags&1)) ) die("corrupt segment header");
  RnnInt I;
  if( !I.Read(r, na) ) die("corrupt model");
  auto ch = GetChunkData(r, len);
  const double t0 = wall();
  if( flags&1 ) {
    byte idx[256] = {};
    for( int k = 0; k<na; k++ ) idx[al[k]] = byte(k);
    for( int pass = 0; pass<2; pass++ ) {   // a second pass only if the device failed
      std::vector<Rangecoder> rc(ch.size());
      for( size_t b = 0; b<ch.size(); b++ ) rc[b].StartDecode(ch[b].first, ch[b].second);
      const int dv = Ocl() ? 1 : 0;
      if( RnnLockstep(I, out, n, csize, al, idx, rc, pool, 1, flags>>1) ) { (dv ? g_st.dev_infer : g_st.host_infer)++; break; }
    }
    g_st.decode_s += wall()-t0;
    if( g_verbose )
      fprintf(stderr, "  rnn segment: %u bytes, %zu lanes, shared models, decoded in %.2fs\n", n, ch.size(), wall()-t0);
    return;
  }
  if( Ocl() && DecodeRnnDev(I, ch, out, n, csize, al, pool) ) {
    g_st.dev_infer++;
    g_st.decode_s += wall()-t0;
    if( g_verbose ) fprintf(stderr, "  rnn segment: %u bytes, %zu lanes, decoded in %.2fs\n", n, ch.size(), wall()-t0);
    return;
  }
  g_st.host_infer++;
  pool.Run((int)ch.size(), [&](int b, int) {
    Rangecoder rc;
    rc.StartDecode(ch[b].first, ch[b].second);
    int hs[RNN_MAXH], lg[256];
    uint f[256];
    I.Start(hs);
    int s = na;
    const uint e = std::min<uint>(n, (b+1)*csize);
    for( uint i = b*csize; i<e; i++ ) {
      I.Step(hs, s, lg);
      s = DecodeSym(rc, f, na, RnnFreqs(lg, na, f));
      out[i] = al[s];
    }
  });
  g_st.decode_s += wall()-t0;
  if( g_verbose ) fprintf(stderr, "  rnn segment: %u bytes, %zu lanes, decoded in %.2fs\n", n, ch.size(), wall()-t0);
}

// ---------------------------------------------------------------------------
// segments and the container
// ---------------------------------------------------------------------------
struct SegPlan { std::vector<Piece> runs; };

static void Gather(const SegPlan& S, const std::vector<std::vector<byte>>& files,
                   std::vector<byte>& d, std::vector<uint>& runs) {
  d.clear(); runs.clear();
  for( auto& p : S.runs ) {
    d.insert(d.end(), files[p.file].begin()+p.off, files[p.file].begin()+p.off+p.len);
    runs.push_back(p.len);
  }
}

static void DecodePayload(int mode, Rd& r, byte* out, uint n,
                          const std::vector<uint>& runs, Pool& pool) {
  if( mode==MODE_RAW ) memcpy(out, r.take(n), n);
  else if( mode==MODE_O0 ) DecodeO0(r, out, n, pool);
  else if( mode==MODE_NET ) DecodeNet(r, out, n, runs, pool);
  else if( mode==MODE_RNN ) DecodeRnn(r, out, n, pool);
  else die("unknown segment mode %d", mode);
}

static void EncodeSegment(const SegPlan& S, const std::vector<std::vector<byte>>& files,
                          Opt& O, Pool& pool, Wr& out, int si, int ns) {
  std::vector<byte> d;
  std::vector<uint> runs;
  Gather(S, files, d, runs);
  const uint n = (uint)d.size();
  int flags = 0;
  if( O.x86 ) {
    const uint nb = X86Detect(d.data(), n);
    if( O.x86==1 || nb ) {
      X86Transform(d.data(), n, 1);
      flags |= MODE_X86;
      if( O.verbose ) fprintf(stderr, "segment %d/%d: x86 code, %u branches in it: transformed\n", si+1, ns, nb);
    }
  }
  uint hist[256] = {0};
  for( byte c : d ) hist[c]++;
  const double o0 = O0Bits(hist, n);
  if( O.verbose )
    fprintf(stderr, "segment %d/%d: %u bytes in %zu run(s), order-0 %.4f bpc\n",
            si+1, ns, n, runs.size(), n ? o0/n : 0.0);
  int best_mode = MODE_RAW;
  Wr best;
  best.put(d.data(), n);
  if( n ) {
    Wr w;
    double bits;
    EncodeO0(d.data(), n, AutoChunk(n, o0/n, O.csize), pool, w, &bits);
    if( w.b.size()<best.b.size() ) { best_mode = MODE_O0; best.b.swap(w.b); }
  }
  for( auto& a : ArchsFor(O, n) ) {
    if( IsRnn(a) ) {
      if( n<O.min_net || n<O.ratio*RnnParams(O.rnn)/2 ) {
        if( O.verbose ) fprintf(stderr, "  rnn skipped: segment too small for its model\n");
        continue;
      }
      Wr w;
      if( !EncodeRnn(d.data(), n, O, pool, o0, w) ) continue;
      if( O.verify ) {
        std::vector<byte> chk(n);
        Rd r(w.b.data(), w.b.data()+w.b.size());
        const double t0 = wall();
        const int v = g_verbose;
        g_verbose = 0;
        const Stats keep = g_st;
        DecodeRnn(r, chk.data(), n, pool);
        g_st = keep;
        g_verbose = v;
        if( memcmp(chk.data(), d.data(), n) ) die("verification failed: decoded segment differs");
        g_st.verify_s += wall()-t0;
        if( O.verbose ) fprintf(stderr, "  verified by decoding (%.1fs)\n", wall()-t0);
      }
      if( w.b.size()<best.b.size() ) { best_mode = MODE_RNN; best.b.swap(w.b); }
      continue;
    }
    NetCfg cfg;
    if( !ParseArch(a.c_str(), cfg) ) die("bad architecture '%s'", a.c_str());
    if( n<O.min_net || n<O.ratio*RawModelBytes(cfg) ) {
      if( O.verbose ) fprintf(stderr, "  %s skipped: segment too small for its model\n", a.c_str());
      continue;
    }
    Wr w;
    if( !EncodeNet(d.data(), n, runs, cfg, O, pool, o0, w) ) continue;
    if( O.verify ) {
      std::vector<byte> chk(n);
      Rd r(w.b.data(), w.b.data()+w.b.size());
      const double t0 = wall();
      DecodeNet(r, chk.data(), n, runs, pool);
      if( memcmp(chk.data(), d.data(), n) ) die("verification failed: decoded segment differs");
      g_st.verify_s += wall()-t0;
      if( O.verbose ) fprintf(stderr, "  verified by decoding (%.1fs)\n", wall()-t0);
    }
    if( w.b.size()<best.b.size() ) { best_mode = MODE_NET; best.b.swap(w.b); }
  }
  if( O.verbose ) fprintf(stderr, "  -> %s, %zu bytes\n", kModeName[best_mode], best.b.size());
  g_st.nseg[best_mode]++;
  g_st.bytes[best_mode] += n;
  out.var(S.runs.size());
  for( auto& p : S.runs ) { out.var(p.file); out.var(p.off); out.var(files[p.file].size()-p.off-p.len); }
  out.u8(best_mode|flags);
  out.put(best.b);
}

static std::vector<byte> ReadFile(const char* path) {
  FILE* f = fopen(path, "rb");
  if( !f ) die("cannot open %s", path);
  std::vector<byte> d;
  byte buf[1<<16];
  size_t k;
  while( (k = fread(buf, 1, sizeof(buf), f))>0 ) d.insert(d.end(), buf, buf+k);
  fclose(f);
  return d;
}
static void WriteFile(const char* path, const byte* d, size_t n) {
  FILE* f = fopen(path, "wb");
  if( !f ) die("cannot create %s", path);
  const bool ok = !n || fwrite(d, 1, n, f)==n;
  if( fclose(f)!=0 || !ok ) die("cannot write %s", path);   // a failed flush is a failed write
}
static const char* BaseName(const char* p) {
  const char* b = p;
  for( const char* q = p; *q; q++ ) if( *q=='/' || *q=='\\' ) b = q+1;
  return b;
}

static void Compress(const std::vector<std::string>& in, const char* outp, Opt& O, Pool& pool) {
  std::vector<std::vector<byte>> files;
  for( auto& p : in ) {
    files.push_back(ReadFile(p.c_str()));
    if( files.back().size()>0xFFFFFFFFu ) die("%s: files of 4 GiB and more are not supported", p.c_str());
  }
  // M: the coded size of the first architecture's model, guessed at 60% of
  // its raw size (3 bits per weight) unless given
  if( O.M<=0 ) {
    NetCfg c;
    if( IsRnn(O.archs[0]) ) O.M = RnnParams(O.rnn)/2;   // ~4 bits per weight
    else { ParseArch(O.archs[0].c_str(), c); O.M = 0.6*RawModelBytes(c); }
  }
  O.s.M = O.M;
  std::vector<Piece> pieces;
  for( uint f = 0; f<files.size(); f++ ) {
    const uint n = (uint)files[f].size();
    if( !n ) continue;
    if( O.segment ) {
      for( auto& r : SegmentFile(files[f].data(), n, O.s) )
        pieces.push_back({f, r.first, r.second-r.first});
    } else pieces.push_back({f, 0, n});
  }
  std::vector<SegPlan> segs;
  if( O.segment && pieces.size()>1 ) {
    for( auto& c : Cluster(pieces, files, O.s) ) segs.push_back({c});
  } else
    for( auto& p : pieces ) segs.push_back({{p}});
  if( O.verbose )
    fprintf(stderr, "%zu file(s), %zu piece(s), %zu segment(s); M = %.0f B\n",
            files.size(), pieces.size(), segs.size(), O.M);
  Wr out;
  out.put("GSTT", 4);
  out.var(files.size());
  for( uint f = 0; f<files.size(); f++ ) {
    const char* b = in.size()>1 ? BaseName(in[f].c_str()) : "";
    out.var(strlen(b));
    out.put(b, strlen(b));
    out.var(files[f].size());
    out.u32(Checksum(files[f].data(), files[f].size()));
  }
  out.var(segs.size());
  for( size_t s = 0; s<segs.size(); s++ ) EncodeSegment(segs[s], files, O, pool, out, (int)s, (int)segs.size());
  WriteFile(outp, out.b.data(), out.b.size());
  size_t tot = 0;
  for( auto& f : files ) tot += f.size();
  if( !O.quiet )
    fprintf(stderr, "%zu -> %zu bytes (%.4f bpc)", tot, out.b.size(), tot ? out.b.size()*8.0/tot : 0.0);
}

static size_t g_dsize = 0, g_asize = 0;   // for the summary line
static void Decompress(const char* inp, const char* outp, int multi, Pool& pool) {
  std::vector<byte> a = ReadFile(inp);
  Rd r(a.data(), a.data()+a.size());
  if( memcmp(r.take(4), "GSTT", 4) ) die("%s is not a gstt archive", inp);
  const size_t nf = r.var();
  if( nf>(1u<<20) ) die("corrupt archive");
  std::vector<std::string> names(nf);
  std::vector<std::vector<byte>> files(nf);
  std::vector<uint> sums(nf);
  for( size_t f = 0; f<nf; f++ ) {
    size_t l = r.var();
    const byte* p = r.take(l);
    names[f].assign((const char*)p, l);
    qword sz = r.var();
    if( sz>0xFFFFFFFFu ) die("corrupt archive");
    files[f].resize(sz);
    sums[f] = r.u32();
  }
  if( !multi && nf!=1 ) die("%s holds %zu files: use x", inp, nf);
  const size_t ns = r.var();
  for( size_t s = 0; s<ns; s++ ) {
    const qword nr = r.var();
    if( nr>size_t(r.e-r.p)/3 ) die("corrupt segment table");   // 3 varints a run
    std::vector<Piece> runs(nr);
    std::vector<uint> rl;
    qword n = 0;
    for( auto& p : runs ) {
      const qword fi = r.var(), off = r.var(), rest = r.var();   // rest: from the run's end to the file's
      // (no sums: off+rest could wrap)
      if( fi>=nf || off>files[fi].size() || rest>files[fi].size()-off ) die("corrupt segment table");
      const qword len = files[fi].size()-off-rest;
      p.file = uint(fi); p.off = off; p.len = uint(len);
      rl.push_back(p.len);
      n += p.len;
    }
    if( n>0xFFFFFFFFu ) die("corrupt segment table");
    const int mode = r.u8();
    if( mode&~(15|MODE_X86) ) die("unknown segment mode %d", mode);
    std::vector<byte> d(n);
    DecodePayload(mode&15, r, d.data(), (uint)n, rl, pool);   // it stops at its end
    if( mode&MODE_X86 ) X86Transform(d.data(), (uint)n, -1);
    if( (mode&15)<4 ) { g_st.nseg[mode&15]++; g_st.bytes[mode&15] += n; }
    qword o = 0;
    for( auto& p : runs ) { memcpy(files[p.file].data()+p.off, d.data()+o, p.len); o += p.len; }
  }
  g_asize = a.size();
  for( size_t f = 0; f<nf; f++ ) {
    g_dsize += files[f].size();
    if( Checksum(files[f].data(), files[f].size())!=sums[f] )
      die("checksum mismatch in file %zu", f);
    if( multi ) {
      // the stored name is data: no directories, so nothing lands outside outp
      std::string nm = BaseName(names[f].c_str());
      if( nm.empty() || nm=="." || nm==".." || nm.find(':')!=std::string::npos ) nm = "file"+std::to_string(f);
      std::string path = std::string(outp)+"/"+nm;
      WriteFile(path.c_str(), files[f].data(), files[f].size());
    } else WriteFile(outp, files[0].data(), files[0].size());
  }
}

static void Usage() {
  fprintf(stderr,
    "usage: gstt c|d [options] input output    compress, decompress a file\n"
    "       gstt a [options] archive files...  compress several files\n"
    "       gstt x [options] archive directory extract them\n"
    "       gstt l [-v]                        list the OpenCL devices and their geometry\n"
    "                                          (-v: and what gstt's kernels get on them)\n"
    "options:\n"
    "  -d N        run the network on OpenCL device N (gstt l lists them; default:\n"
    "              the host only).  Archives decode the same with or without -d\n"
    "  -v          statistics: per-segment details, times, device kernel times\n"
    "  -q          quiet      -k  verify each coded segment by decoding it\n"
    "  -t N        threads (all cores)\n"
    "compression options:\n"
    "  -a A[,A..]  architectures to try, the smallest result is kept (default:\n"
    "              rnn for segments of 128 KiB and up, else 4x4:q127)\n"
    "              rnn: the recurrent net of PLAN.md (a GRU, see -H/-B/-W/-C)\n"
    "              LxK[:gG][:dAxB..][:hAxB..][:b][:qQ]  L layers of K terms,\n"
    "              G groups per mode, dims (product 256), hidden dims, biases,\n"
    "              weights: Q a power of two: {0,+-1,+-2,..,+-Q} (the document's\n"
    "              grids, q2 if not given); any other Q: the integers -Q..Q\n"
    "  -e N        epochs (200; rnn: 300)  -b N   batch size (2048)\n"
    "  -l A,B      learning rate, start and end (by terms per layer, Table 1)\n"
    "  -L X        weight of the model-size penalty (1)\n"
    "  -p N        position bits (-1: as many as the longest run needs)\n"
    "  -c N        bytes per independently coded chunk (auto)\n"
    "  -M N        model size estimate for segmentation, bytes (auto)\n"
    "  -S N        largest segment (4194304)      -n   no segmentation/clustering\n"
    "  -P N        pruning proxy: 0 order-0, 1 adaptive order-1 (0)\n"
    "  -r X        min segment bytes per raw model byte (8)\n"
    "  -m N        adaptive stage: 1 try it and keep the smaller (default), 0 off\n"
    "  -s N        seed          -V N  trainer output of the LxK networks (1)\n"
    "rnn options:\n"
    "  -H h,e[,T]  state size, embedding size (multiples of 16), BPTT window\n"
    "              (80,32,32; h 96 for segments of 500 KB and more)\n"
    "  -B X        learning rate (0.012)\n"
    "  -W X        average of the weights over the last 20%% of training, decay (0.998; 0 off)\n"
    "  -C N        adaptive models shared by all lanes: 2 try them, keep the smaller\n"
    "              (default), 1 always, 0 off\n"
    "  -x N        x86 branch transform: 2 when the segment looks like x86 code\n"
    "              (default), 1 always, 0 off\n");
  exit(1);
}

static void Report(char cmd, double secs) {
  fprintf(stderr, "stats:\n  segments:");
  const char* sep = " ";
  for( int m = 0; m<4; m++ )
    if( g_st.nseg[m] ) { fprintf(stderr, "%s%d %s (%zu B)", sep, g_st.nseg[m], kModeName[m], g_st.bytes[m]); sep = ", "; }
  fprintf(stderr, "\n");
  if( cmd=='c' || cmd=='a' ) {
    if( g_st.rnn_lanes )
      fprintf(stderr, "  rnn: %zu B model + %zu B data, %d lanes, %d segment(s) with shared models\n",
              g_st.rnn_model, g_st.rnn_data, g_st.rnn_lanes, g_st.rnn_shared);
    if( g_st.dev_steps+g_st.host_steps )
      fprintf(stderr, "  rnn training %.1fs: %ld windows on the device, %ld on the host (%.1f ms each)\n",
              g_st.train_s, g_st.dev_steps, g_st.host_steps,
              1000*g_st.train_s/double(g_st.dev_steps+g_st.host_steps));
    if( g_st.code_s+g_st.shared_s )
      fprintf(stderr, "  rnn coding %.1fs: independent lanes %.1fs, shared models %.1fs\n",
              g_st.code_s+g_st.shared_s, g_st.code_s, g_st.shared_s);
    if( g_st.verify_s ) fprintf(stderr, "  verification %.1fs\n", g_st.verify_s);
  } else if( g_st.decode_s )
    fprintf(stderr, "  rnn decoding %.2fs\n", g_st.decode_s);
  if( g_st.dev_infer+g_st.host_infer )
    fprintf(stderr, "  rnn inference: %d segment(s) on the device, %d on the host\n", g_st.dev_infer, g_st.host_infer);
  fprintf(stderr, "  total %.2fs\n", secs);
  if( g_ocl && (g_ocl->ok || g_st.dev_steps || g_st.dev_infer) ) g_ocl->Report(stderr);
}

int main(int argc, char** argv) {
#if defined(__SSE3__)
  _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
  _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
  if( argc>=2 && !strcmp(argv[1], "l") ) {
    const bool v = argc>2 && !strcmp(argv[2], "-v");
    OclList(stdout, v ? RnnClListKernels : 0);
    return 0;
  }
  if( argc<3 || argv[1][1] ) Usage();
  const char cmd = argv[1][0];
  Opt O;
  std::vector<std::string> pos;
  for( int i = 2; i<argc; i++ ) {
    const char* a = argv[i];
    if( a[0]!='-' || !a[1] ) { pos.push_back(a); continue; }
    auto val = [&]() -> const char* { if( a[2] ) return a+2; if( i+1>=argc ) Usage(); return argv[++i]; };
    switch( a[1] ) {
      case 'a': {
        std::string s = val();
        size_t b = 0, e;
        while( (e = s.find(',', b))!=std::string::npos ) { O.archs.push_back(s.substr(b, e-b)); b = e+1; }
        O.archs.push_back(s.substr(b));
        break;
      }
      case 'e': O.t.epochs = O.rnn.epochs = atoi(val()); break;
      case 'H': sscanf(val(), "%d,%d,%d", &O.rnn.h, &O.rnn.e, &O.rnn.T); O.rnn_auto_h = 0; break;
      case 'B': O.rnn.lr = (float)atof(val()); break;
      case 'W': O.rnn.ema = (float)atof(val()); break;
      case 'C': O.lcm = atoi(val()); break;
      case 'x': O.x86 = atoi(val()); break;
      case 'b': O.t.batch = atoi(val()); break;
      case 'l': sscanf(val(), "%f,%f", &O.t.lr0, &O.t.lr1); break;
      case 'L': O.t.penalty = O.rnn.lam = atof(val()); break;
      case 'p': O.pbits = atoi(val()); break;
      case 'c': O.csize = (uint)atoi(val()); break;
      case 't': O.threads = atoi(val()); break;
      case 'M': O.M = atof(val()); break;
      case 'S': O.s.cap = (uint)atof(val()); break;
      case 'P': O.s.proxy = atoi(val()); break;
      case 'r': O.ratio = atof(val()); break;
      case 's': O.t.seed = O.rnn.seed = strtoull(val(), 0, 10); break;
      case 'n': O.segment = 0; break;
      case 'Q': O.t.quant = atoi(val()); break;
      case 'R': O.t.restarts = atoi(val()); break;
      case 'X': { int x = atoi(val()); O.t.ste = x&1; O.t.clamp = (x>>1)&1; break; }
      case 'v': O.verbose = 1; break;
      case 'k': O.verify = 1; break;
      case 'd': O.device = atoi(val()); break;
      case 'q': O.quiet = 1; break;
      case 'V': O.t.verbose = atoi(val()); break;
      case 'm': O.use_cm = atoi(val()); break;
      case 'Y': sscanf(val(), "%d,%d,%d", &O.cm.lr, &O.cm.limit, &O.cm.hbits); break;
      default: Usage();
    }
  }
  if( O.archs.empty() ) { O.auto_arch = 1; O.archs.push_back(kArchLarge); }
  for( auto& a : O.archs ) { NetCfg c; if( !IsRnn(a) && !ParseArch(a.c_str(), c) ) die("bad architecture '%s'", a.c_str()); }
  if( O.rnn.h<16 || O.rnn.h>RNN_MAXH || O.rnn.h%16 || O.rnn.e<16 || O.rnn.e>RNN_MAXE || O.rnn.e%16 || O.rnn.T<1 )
    die("-H: h and e must be multiples of 16 (h <= %d, e <= %d)", RNN_MAXH, RNN_MAXE);
  if( O.threads<=0 ) O.threads = (int)std::thread::hardware_concurrency();
  if( O.threads<=0 ) O.threads = 1;
  if( O.quiet ) O.verbose = 0;
  g_verbose = O.verbose;
  Pool pool;
  pool.Init(O.threads);
  OclDev dev;
  if( O.device>=0 ) {
    if( dev.Open(O.device, O.verbose) ) {
      g_ocl = &dev;
      if( O.verbose ) fprintf(stderr, "opencl device %d: %s\n", O.device, dev.name.c_str());
    } else fprintf(stderr, "gstt: running on the host\n");
  }
  const double t0 = wall();
  if( cmd=='c' ) {
    if( pos.size()!=2 ) Usage();
    Compress({pos[0]}, pos[1].c_str(), O, pool);
  } else if( cmd=='a' ) {
    if( pos.size()<2 ) Usage();
    Compress(std::vector<std::string>(pos.begin()+1, pos.end()), pos[0].c_str(), O, pool);
  } else if( cmd=='d' ) {
    if( pos.size()!=2 ) Usage();
    Decompress(pos[0].c_str(), pos[1].c_str(), 0, pool);
  } else if( cmd=='x' ) {
    if( pos.size()!=2 ) Usage();
    Decompress(pos[0].c_str(), pos[1].c_str(), 1, pool);
  } else Usage();
  const double secs = wall()-t0;
  if( (cmd=='d' || cmd=='x') && !O.quiet )
    fprintf(stderr, "%zu -> %zu bytes", g_asize, g_dsize);
  if( !O.quiet ) fprintf(stderr, ", %.2fs%s\n", secs, Ocl() ? " (opencl)" : "");
  if( O.verbose ) Report(cmd, secs);
  g_ocl = 0;
  return 0;
}
