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

enum { MODE_RAW = 0, MODE_O0 = 1, MODE_NET = 2 };
enum { CHUNK_MAX = 65535 };   // coded chunks carry a 2-byte length

struct Opt {
  std::vector<std::string> archs;
  TrainOpt t;
  SegOpt s;
  int threads = 0, pbits = -1, verify = 0, segment = 1, quiet = 0;
  uint csize = 0, min_net = 4096;
  double ratio = 8;      // a network must have this much data per raw byte
  double M = 0;
  std::string dump;      // TEMP: write the trained model here
  CMOpt cm;
  int use_cm = 1;        // also try the adaptive stage (extension), keep the smaller
};

static double RawModelBytes(const NetCfg& c) {
  double b = 0;
  for( int l = 0; l<c.nl; l++ ) {
    const LayerCfg& L = c.L[l];
    for( int n = 0; n<L.N; n++ ) b += double(L.K)*L.G*L.a[n]*L.b[n]*3/8;
    if( L.bias ) b += L.outsz();
  }
  return b;
}

static void AlphaOf(const byte* d, uint n, byte* mask, byte* al, int& na) {
  memset(mask, 0, 256);
  for( uint i = 0; i<n; i++ ) mask[d[i]] = 1;
  na = 0;
  for( int i = 0; i<256; i++ ) if( mask[i] ) al[na++] = byte(i);
}
static void PutAlpha(Wr& w, const byte* mask) {
  for( int i = 0; i<256; i += 8 ) {
    uint b = 0;
    for( int j = 0; j<8; j++ ) b |= mask[i+j]<<j;
    w.u8(b);
  }
}
static void GetAlpha(Rd& r, byte* mask, byte* al, int& na) {
  na = 0;
  for( int i = 0; i<256; i += 8 ) {
    uint b = r.u8();
    for( int j = 0; j<8; j++ ) mask[i+j] = (b>>j)&1;
  }
  for( int i = 0; i<256; i++ ) if( mask[i] ) al[na++] = byte(i);
}

// What each position is coded with: start, frequency and total.
struct SymCode { uint lo, f, tot; };

// Codes the chunks [c*csize, (c+1)*csize) in parallel, each with its own
// range coder.  Returns false if a chunk does not fit its 2-byte length.
static bool CodeChunks(const std::vector<SymCode>& sc, uint csize, Pool& pool,
                       std::vector<std::vector<byte>>& ch) {
  const uint n = (uint)sc.size(), nc = (n+csize-1)/csize;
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
static void PutChunks(Wr& w, const std::vector<std::vector<byte>>& ch) {
  for( auto& c : ch ) { w.u16((uint)c.size()); w.put(c); }
}
static std::vector<std::pair<const byte*, const byte*>> GetChunks(Rd& r, uint n, uint csize) {
  std::vector<std::pair<const byte*, const byte*>> v;
  for( uint c = 0; c<(n+csize-1)/csize; c++ ) {
    uint len = r.u16();
    const byte* p = r.take(len);
    v.push_back({p, p+len});
  }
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
  PutAlpha(w, mask);
  for( int i = 0; i<na; i++ ) w.u16(f[al[i]]);
  w.var(csize);
  PutChunks(w, ch);
  return true;
}

static void DecodeO0(Rd& r, byte* out, uint n, Pool& pool) {
  byte mask[256], al[256];
  int na;
  GetAlpha(r, mask, al, na);
  uint f[256], cum[257] = {0};
  for( int i = 0; i<na; i++ ) { f[i] = r.u16(); cum[i+1] = cum[i]+f[i]; }
  if( na==0 || cum[na]!=(1u<<15) ) die("corrupt order-0 table");
  uint csize = (uint)r.var();
  if( !csize ) die("corrupt chunk size");
  auto ch = GetChunks(r, n, csize);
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
  int na = 0;
  for( int i = 0; i<256; i++ ) if( mask[i] ) al[na++] = byte(i);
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
  int na = 0;
  for( int i = 0; i<256; i++ ) if( mask[i] ) al[na++] = byte(i);
  const uint n = C.n, nc = (n+csize-1)/csize;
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
  GetAlpha(r, mask, al, na);
  if( na<1 ) die("corrupt alphabet");
  int pbits = r.u8();
  uint csize = (uint)r.var();
  if( !csize || pbits>NIN/2 ) die("corrupt segment header");
  const int stage = r.u8();
  CMOpt co;
  if( stage>1 ) die("corrupt segment header");
  if( stage ) { co.lr = r.u8(); co.limit = (int)r.var(); co.hbits = r.u8(); }
  if( co.limit>1023 || co.hbits>24 ) die("corrupt segment header");
  size_t ml = r.var();
  const byte* mp = r.take(ml);
  IntNet I;
  Rd mr(mp, mp+ml);
  if( !I.Read(mr) ) die("corrupt model");
  auto ch = GetChunks(r, n, csize);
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
        const uint v = rc[j].rc_GetFreq(tot);
        uint lo = 0;
        int k = 0;
        while( k<na-1 && lo+f[k]<=v ) lo += f[k++];
        rc[j].rc_Process(lo, f[k], tot);
        out[i] = al[k];
      }
    }
  });
  if( !pool.n_threads ) prog.Done(csize);
}

static uint AutoChunk(uint n, double o0bpc, uint user) {
  if( user ) return user;
  uint c = std::max<uint>(4096, (n+63)/64);
  // a chunk's coded size must fit 2 bytes; order-0 is a safe guess at it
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
  M.Init(O.t.seed, O.t.ladder);
  M.quant = O.t.quant;
  M.ste = O.t.ste;
  M.clamp = O.t.clamp;
  for( int i = 0; i<256; i++ ) M.alpha[i] = mask[i];
  if( !O.quiet )
    fprintf(stderr, "  %s: %d terms, %d weights, %.0f B raw, chunks of %u, %d position bits\n",
            ArchName(cfg).c_str(), M.Terms(), M.nw, RawModelBytes(cfg), csize, C.pbits);
  TrainOpt to = O.t;
  to.verbose = O.quiet ? 0 : O.t.verbose;
  Trainer tr(M, C, to, pool);
  const double t0 = wall();
  const double est = tr.Train(o0bits);
  if( est>=1e30 ) return false;
  if( getenv("GSTT_CMF") ) {   // TEMP: the float network with the adaptive stage
    CM* cm = new CM;
    cm->Init(O.cm, n);
    std::vector<byte> out;
    Rangecoder rc;
    rc.StartEncode(&out);
    double nb = 0;
    tr.ForEachFloat([&](uint i, const v16f* z, int j) {
      float zm = -1e30f;
      for( int e = 0; e<256; e++ ) if( mask[e] ) zm = std::max(zm, z[e][j]);
      uint F[256];
      double tot = 0;
      for( int e = 0; e<256; e++ ) {
        F[e] = 0;
        if( !mask[e] ) continue;
        const double v = z[e][j]-zm;
        F[e] = (v<-20 ? 0u : uint(ldexp(1.0, 20)*exp2(v)))+1;
        tot += F[e];
      }
      nb += log2(tot/F[d[i]]);
      cm->Code(rc, F, d[i], 0);
    });
    rc.FinishEncode();
    fprintf(stderr, "  [float network alone %.0f B, with CM %zu B]\n", nb/8, out.size());
    delete cm;
  }
  IntNet I0, I;
  Export(M, I0);
  Wr mw;
  I0.Write(mw);
  Rd mr(mw.b.data(), mw.b.data()+mw.b.size());
  if( !I.Read(mr) ) {
    // e.g. a linear grid whose products outgrow the exact 2^24 range
    if( !O.quiet ) fprintf(stderr, "  %s: the exported model fails its range checks, skipped\n", ArchName(cfg).c_str());
    return false;
  }
  if( !O.dump.empty() ) {
    Wr dw;
    dw.u8(C.pbits);
    dw.var(mw.b.size());
    dw.put(mw.b);
    FILE* f = fopen(O.dump.c_str(), "wb");
    if( f ) { fwrite(dw.b.data(), 1, dw.b.size(), f); fclose(f); }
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
  PutAlpha(w, mask);
  w.u8(C.pbits);
  w.var(csize);
  w.u8(stage);
  if( stage ) { w.u8(co.lr); w.var(co.limit); w.u8(co.hbits); }
  w.var(mw.b.size());
  w.put(mw.b);
  PutChunks(w, ch);
  if( !O.quiet ) {
    fprintf(stderr, "  trained in %.0fs: estimate %.0f B; %zu B model + data %zu B (%.4f bpc, %.0f B ideal) static",
            wall()-t0, est/8, mw.b.size(), cs, cs*8.0/n, bits/8);
    if( O.use_cm ) fprintf(stderr, ", %zu B (%.4f bpc) adaptive", csc, csc*8.0/n);
    fprintf(stderr, "; %zu chunks of %u\n", ch.size(), csize);
  }
  return true;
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
  else die("unknown segment mode %d", mode);
}

static void EncodeSegment(const SegPlan& S, const std::vector<std::vector<byte>>& files,
                          Opt& O, Pool& pool, Wr& out, int si, int ns) {
  std::vector<byte> d;
  std::vector<uint> runs;
  Gather(S, files, d, runs);
  const uint n = (uint)d.size();
  uint hist[256] = {0};
  for( byte c : d ) hist[c]++;
  const double o0 = O0Bits(hist, n);
  if( !O.quiet )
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
  for( auto& a : O.archs ) {
    NetCfg cfg;
    if( !ParseArch(a.c_str(), cfg) ) die("bad architecture '%s'", a.c_str());
    if( n<O.min_net || n<O.ratio*RawModelBytes(cfg) ) {
      if( !O.quiet ) fprintf(stderr, "  %s skipped: segment too small for its model\n", a.c_str());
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
      if( !O.quiet ) fprintf(stderr, "  verified by decoding (%.1fs)\n", wall()-t0);
    }
    if( w.b.size()<best.b.size() ) { best_mode = MODE_NET; best.b.swap(w.b); }
  }
  static const char* mn[] = {"raw", "order-0", "network"};
  if( !O.quiet ) fprintf(stderr, "  -> %s, %zu bytes\n", mn[best_mode], best.b.size());
  out.var(S.runs.size());
  for( auto& p : S.runs ) { out.var(p.file); out.var(p.off); out.var(p.len); }
  out.u8(best_mode);
  out.var(best.b.size());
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
  if( n && fwrite(d, 1, n, f)!=n ) die("cannot write %s", path);
  fclose(f);
}
static const char* BaseName(const char* p) {
  const char* b = p;
  for( const char* q = p; *q; q++ ) if( *q=='/' || *q=='\\' ) b = q+1;
  return b;
}

static void Compress(const std::vector<std::string>& in, const char* outp, Opt& O, Pool& pool) {
  std::vector<std::vector<byte>> files;
  for( auto& p : in ) files.push_back(ReadFile(p.c_str()));
  // M: the coded size of the first architecture's model, guessed at 60% of
  // its raw size (3 bits per weight) unless given
  if( O.M<=0 ) {
    NetCfg c;
    ParseArch(O.archs[0].c_str(), c);
    O.M = 0.6*RawModelBytes(c);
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
  if( !O.quiet )
    fprintf(stderr, "%zu file(s), %zu piece(s), %zu segment(s); M = %.0f B\n",
            files.size(), pieces.size(), segs.size(), O.M);
  Wr out;
  out.put("GSTT", 4);
  out.u8(1);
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
  fprintf(stderr, "%zu -> %zu bytes (%.4f bpc)\n", tot, out.b.size(), tot ? out.b.size()*8.0/tot : 0.0);
}

static void Decompress(const char* inp, const char* outp, int multi, Pool& pool) {
  std::vector<byte> a = ReadFile(inp);
  Rd r(a.data(), a.data()+a.size());
  if( memcmp(r.take(4), "GSTT", 4) || r.u8()!=1 ) die("%s is not a gstt archive", inp);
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
    if( sz>(qword(1)<<32) ) die("corrupt archive");
    files[f].resize(sz);
    sums[f] = r.u32();
  }
  if( !multi && nf!=1 ) die("%s holds %zu files: use x", inp, nf);
  const size_t ns = r.var();
  for( size_t s = 0; s<ns; s++ ) {
    std::vector<Piece> runs(r.var());
    std::vector<uint> rl;
    qword n = 0;
    for( auto& p : runs ) {
      p.file = (uint)r.var(); p.off = r.var(); p.len = (uint)r.var();
      if( p.file>=nf || p.off+p.len>files[p.file].size() ) die("corrupt segment table");
      rl.push_back(p.len);
      n += p.len;
    }
    const int mode = r.u8();
    const size_t pl = r.var();
    const byte* pp = r.take(pl);
    std::vector<byte> d(n);
    Rd pr(pp, pp+pl);
    DecodePayload(mode, pr, d.data(), (uint)n, rl, pool);
    qword o = 0;
    for( auto& p : runs ) { memcpy(files[p.file].data()+p.off, d.data()+o, p.len); o += p.len; }
  }
  for( size_t f = 0; f<nf; f++ ) {
    if( Checksum(files[f].data(), files[f].size())!=sums[f] )
      die("checksum mismatch in file %zu", f);
    if( multi ) {
      std::string path = std::string(outp)+"/"+(names[f].empty() ? "file" : names[f]);
      WriteFile(path.c_str(), files[f].data(), files[f].size());
    } else WriteFile(outp, files[0].data(), files[0].size());
  }
}

// TEMP experiment: a stored model over a file, the network alone and with
// the adaptive stage
static void TestCM(const char* mpath, const char* fpath, Opt& O, Pool& pool) {
  std::vector<byte> mb = ReadFile(mpath), d = ReadFile(fpath);
  Rd r(mb.data(), mb.data()+mb.size());
  const int pbits = r.u8();
  const size_t ml = r.var();
  const byte* mp = r.take(ml);
  IntNet I;
  Rd mr(mp, mp+ml);
  if( !I.Read(mr) ) die("bad model");
  if( getenv("GSTT_WDUMP") ) {   // TEMP: the weights, one int8 per weight, matrix after matrix
    FILE* f = fopen(getenv("GSTT_WDUMP"), "wb");
    for( auto& m : I.q ) fwrite(m.data(), 1, m.size(), f);
    fclose(f);
    fprintf(stderr, "%zu matrices\n", I.q.size());
  }
  const uint n = (uint)d.size();
  const uint csize = O.csize ? O.csize : n;
  byte mask[256], al[256];
  int na;
  AlphaOf(d.data(), n, mask, al, na);
  SegCtx C;
  C.Build(d.data(), n, {n}, csize, pbits);
  const uint nc = (n+csize-1)/csize;
  std::vector<InferBufs> B(pool.n_threads);
  for( auto& b : B ) b.Init(I.maxsz);
  std::vector<std::vector<byte>> ch(nc);
  std::vector<double> nb(nc, 0.0);
  const double t0 = wall();
  pool.Run(nc, [&](int c, int t) {
    InferBufs& b = B[t];
    CM* cm = new CM;
    cm->Init(O.cm, csize);
    Rangecoder rc;
    rc.StartEncode(&ch[c]);
    uint f[256], F[256];
    const uint s0 = c*csize, s1 = std::min(n, s0+csize);
    for( uint i0 = s0; i0<s1; i0 += LANES ) {
      const int nl = (int)std::min<uint>(LANES, s1-i0);
      b.X.zero();
      for( int j = 0; j<nl; j++ )
        PutInput(d.data(), i0+j, C.hs[i0+j], C.pos[i0+j], pbits, (float*)b.X.data(), j);
      I.Forward(b.X.data(), b.z.data(), b.s);
      for( int j = 0; j<nl; j++ ) {
        const uint tot = LogitFreqs((const int*)b.z.data()+j, al, na, f);
        memset(F, 0, sizeof(F));
        int ks = 0;
        for( int k = 0; k<na; k++ ) { F[al[k]] = getenv("GSTT_NONET") ? 1 : f[k]; if( al[k]==d[i0+j] ) ks = k; }
        nb[c] += CodeBits(f[ks], tot);
        cm->Code(rc, F, d[i0+j], 0);
      }
    }
    rc.FinishEncode();
    delete cm;
  });
  double tb = 0;
  size_t cs = 0;
  for( uint c = 0; c<nc; c++ ) { tb += nb[c]; cs += ch[c].size()+2; }
  fprintf(stderr, "model %zu B, %u chunks of %u: network alone %.0f B (%.4f bpc), with CM %zu B (%.4f bpc), %.1fs\n",
          ml, nc, csize, tb/8, tb/n, cs, cs*8.0/n, wall()-t0);
}

static void Usage() {
  fprintf(stderr,
    "usage: gstt c <input> <output> [options]     compress a file\n"
    "       gstt d <input> <output> [-t N]        decompress a file\n"
    "       gstt a <archive> <files...> [options] compress several files\n"
    "       gstt x <archive> <directory> [-t N]   extract them\n"
    "options:\n"
    "  -a A[,A..]  architectures to try, the smallest result is kept (5x8):\n"
    "              LxK[:gG][:dAxB..][:hAxB..][:b][:qQ]  L layers of K terms,\n"
    "              G groups per mode, dims (product 256), hidden dims, biases,\n"
    "              weights in {0,+-1,..,+-Q}\n"
    "  -e N        epochs (200)            -b N   batch size (2048)\n"
    "  -l A,B      learning rate, start and end (by terms per layer, Table 1)\n"
    "  -L X        weight of the model-size penalty (1)\n"
    "  -p N        position bits (-1: as many as the longest run needs)\n"
    "  -c N        bytes per independently coded chunk (auto)\n"
    "  -t N        threads (all cores)\n"
    "  -M N        model size estimate for segmentation, bytes (auto)\n"
    "  -S N        largest segment (4194304)      -n   no segmentation/clustering\n"
    "  -P N        pruning proxy: 0 order-0, 1 adaptive order-1 (0)\n"
    "  -r X        min segment bytes per raw model byte (8)\n"
    "  -s N        seed          -v  verify by decoding          -q  quiet\n");
  exit(1);
}

int main(int argc, char** argv) {
#if defined(__SSE3__)
  _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
  _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
  if( argc<3 ) Usage();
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
      case 'e': O.t.epochs = atoi(val()); break;
      case 'b': O.t.batch = atoi(val()); break;
      case 'l': sscanf(val(), "%f,%f", &O.t.lr0, &O.t.lr1); break;
      case 'L': O.t.penalty = atof(val()); break;
      case 'p': O.pbits = atoi(val()); break;
      case 'c': O.csize = (uint)atoi(val()); break;
      case 't': O.threads = atoi(val()); break;
      case 'M': O.M = atof(val()); break;
      case 'S': O.s.cap = (uint)atof(val()); break;
      case 'P': O.s.proxy = atoi(val()); break;
      case 'r': O.ratio = atof(val()); break;
      case 's': O.t.seed = strtoull(val(), 0, 10); break;
      case 'n': O.segment = 0; break;
      case 'Q': O.t.quant = atoi(val()); break;
      case 'R': O.t.restarts = atoi(val()); break;
      case 'W': O.t.warm = atof(val()); break;
      case 'Z': O.t.srel = atoi(val()); break;
      case 'I': O.t.ladder = atoi(val()); break;
      case 'X': { int x = atoi(val()); O.t.ste = x&1; O.t.clamp = (x>>1)&1; break; }
      case 'v': O.verify = 1; break;
      case 'q': O.quiet = 1; break;
      case 'V': O.t.verbose = atoi(val()); break;
      case 'D': O.dump = val(); break;
      case 'J': O.t.inq = atoi(val()); break;
      case 'F': O.t.fit = atoi(val()); break;
      case 'm': O.use_cm = atoi(val()); break;
      case 'Y': sscanf(val(), "%d,%d,%d,%d", &O.cm.lr, &O.cm.limit, &O.cm.hbits, &O.cm.flags); break;
      default: Usage();
    }
  }
  if( O.archs.empty() ) O.archs.push_back("5x8");
  for( auto& a : O.archs ) { NetCfg c; if( !ParseArch(a.c_str(), c) ) die("bad architecture '%s'", a.c_str()); }
  if( O.threads<=0 ) O.threads = (int)std::thread::hardware_concurrency();
  if( O.threads<=0 ) O.threads = 1;
  Pool pool;
  pool.Init(O.threads);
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
  } else if( cmd=='m' ) {
    if( pos.size()!=2 ) Usage();
    TestCM(pos[0].c_str(), pos[1].c_str(), O, pool);
  } else Usage();
  fprintf(stderr, "%.2fs\n", wall()-t0);
  return 0;
}
