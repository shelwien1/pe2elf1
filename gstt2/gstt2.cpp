// gstt2 - lossless compression with a context-mixing bank that codes many
// lanes in parallel, on the host or an OpenCL device, and a per-segment
// recurrent network that corrects it.
//
// One translation unit, as coder0 and gstt: the .inc files carry no system
// includes of their own.  See README.md.
#include "common.inc"
#include "progress.inc"
#include "relaunch.inc"
#include "pool.inc"
#include "ac.inc"
#include "tabs.inc"
#include "net.inc"
#include "bank.inc"
#include "ocl.inc"
#include "bank_cl.inc"
#include "many_cl.inc"
#include "train.inc"
#include "seg.inc"
#include "x86.inc"
#include "net_cpu.inc"
#include "net_cl.inc"
#include "mem_cl.inc"
#include "multi.inc"

enum { MODE_RAW = 0, MODE_BANK = 1, MODE_X86 = 16 };
static const char* const kModeName[2] = {"raw", "bank"};

struct Opt {
  int threads = 0, verbose = 0, quiet = 0, verify = 0;
  std::vector<int> devices;      // -d: OpenCL devices, below 0: the host
  int net = 2;                   // 0 bank only, 1 always the network, 2 try it and keep the smaller
  int x86 = 2;                   // 0 off, 1 always, 2 when the segment looks like x86 code
  int search = 1;                // rounds of the context search
  int segment = 1;
  uint csize = 0;                // bytes per lane (0: auto)
  // for a device's decoding speed: 1312 lanes are 16 on each of an RTX 3090's
  // 82 SMs, and 8 contexts take a lane's 32 work-items one pass a part
  uint lanes = 1312;             // auto: at most this many lanes, of 2 KB or more (0: of 4 KB, up to BK_MAXLANES)
  uint maxctx = 8;               // contexts a segment at most (0: SEARCH_MAXC)
  int epoch = 8;                 // bytes a lane codes between two updates of the bank
  int gt = 5, gn = 2;            // the bank's first layer: learns from 1 in 2^gn of the bits with |error| < 128<<gt
  uint min_net = 65536;          // smallest segment that gets a network
  int ft = 40;                   // epochs of a fine-tune from a start (0: every network from scratch)
  std::string start_in, start_out;   // -w: a start from a file; -N: the last network trained in full, to one
  int slots = 0;                     // -j: segments trained at once on the device (0: as many as fill it)
  bool builtin = true;               // the built-in starts (-w none: not)
  SegOpt s;
  NetOpt no;
};

struct Stats {
  int nseg[2] = {}, nnet = 0;
  size_t bytes[2] = {}, model = 0;
  double search_s = 0, bank_s = 0, train_s = 0, code_s = 0, verify_s = 0;
  // decoding: the time (of one backend, its segments'; of several, from the
  // first segment's start to the last one's end), the headers', all of it
  double decode_s = 0, parse_s = 0, all_s = 0;
  size_t decoded = 0;            // bytes the bank decoded, and how many of them devices
  size_t dev_decoded = 0;
  long windows = 0, dev_windows = 0;
};
static Stats g_st;
// -v's lines of the segment being prepared go here while an earlier one's
// are shown (0: to stderr)
static std::string* g_vlog = 0;
static void vsay(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  if( !g_vlog ) g_prog.Say(fmt, ap);
  else { char b[512]; vsnprintf(b, sizeof(b), fmt, ap); *g_vlog += b; }
  va_end(ap);
}

// ---------------------------------------------------------------------------
// The bank's configuration
// ---------------------------------------------------------------------------
static int PoolIndex(const char* s) {
  for( int k = 0; k<BK_POOL; k++ ) if( !strcmp(kPool[k], s) ) return k;
  die("internal: no context %s", s);
}
static std::vector<byte> Ctxs(const char* list) {
  std::vector<byte> v;
  std::string s = list;
  for( size_t b = 0; b<s.size(); ) {
    size_t e = s.find(' ', b);
    if( e==std::string::npos ) e = s.size();
    if( e>b ) v.push_back(byte(PoolIndex(s.substr(b, e-b).c_str())));
    b = e+1;
  }
  return v;
}

// the record length: the distance at which bytes repeat most often, if that
// is clearly more often than at distance 1..3 and than chance.  Distance r
// counts the bytes at r, r+step, r+2*step ... that differ from the byte
// before, and those of them equal to the byte r back: sample k of every r
// meets byte k*step, so the counts go by k, all r at once (contiguous bytes,
// vectorized; 0.6 s -> 0.05 s for 3.4 MB here)
static uint FindRecord(const byte* d, uint n) {
  if( n<4096 ) return 0;
  const uint step = std::max(1u, n/200000)*3, rm = std::min(4096u, n/8-1);
  std::vector<uint> M(rm+1, 0), C(rm+1, 0);
  for( qword b = 0; b+1<n; b += step ) {
    const uint e = uint(std::min<qword>(rm, n-1-b)), y = d[b];
    const byte* p = d+b;
    uint* m = M.data();
    uint* c = C.data();
    for( uint r = 1; r<=e; r++ ) { const uint a = p[r]!=p[r-1]; m[r] += a; c[r] += a&(p[r]==y); }
  }
  uint best = 0;
  double bs = 0, near = 0;
  for( uint r = 1; r<=rm; r++ ) {
    const uint c = C[r], m = M[r];
    const double q = m ? double(c)/m-0.00001*r : 0;
    if( r<=3 ) near = std::max(near, q);
    if( q>bs*1.02 ) { bs = q; best = r; }
  }
  return best>3 && bs>near*1.3 && bs>0.08 ? best : 0;
}

static double TextScore(const byte* d, uint n) {     // fraction of letters, spaces and line breaks
  uint t = 0;
  for( uint i = 0; i<n; i++ ) { const int c = d[i]|32; t += (c>='a' && c<='z') || d[i]==' ' || d[i]==10; }
  return n ? double(t)/n : 0;
}

static const char* const kText = "o1 o2 o3 o4 o6 w w+W c P+o2 i2 c+l P+w";
static const char* const kBin = "o1 o2 o3 o4 o6 b2 b3 b2+b3 b1+b3 b2+b4 i1 i2 P P+o1 P+o2 P+b2 P+b3 b3+b4";
static const char* const kRec = " r1,0 r1,0+o1";
static const char* const kImg = " r1,-1:e0+r1,0+r1,1:7+b1:1f r1,0+r2,0+b1:f";

// The device's bank, unless it was caught in an error: it has to agree with
// the host's to the bit
static std::atomic<bool> g_nodev{false};
static std::vector<OclDev*> g_used;              // the devices that Report shows
template <class F> static bool OnDev(F run) { return !g_nodev && DevRun(run); }
static void DropDev(const char* what) {
  if( !g_nodev.exchange(true) ) say("gstt2: opencl: %s: the host runs the bank instead\n", what);
  g_re.nodev = 1;
}

// the bank's cost in bytes over the first steps of every lane, by the
// device; dump: its p of every coded bit
static bool DevCost(const BankCfg& c, const byte* d, uint n, const Tree& tr, uint steps, double& cost, word* dump = 0) {
  if( !OnDev([&](BankCl* D) { return D->Run(0, c, const_cast<byte*>(d), n, tr, 0, steps, 0, {}, 0, dump, &cost); }) ) return false;
  cost /= 8;
  return true;
}
// The device's search: the candidates' mixers together, on the contexts'
// streams of the segment's sample (BankCl::SrchCosts), the costs DevCost's.
// g_srch: ChooseBank's number, so that the streams serve the calls of one
// segment.  GSTT2_CL_SRCHCHK=1: each cost compared with DevCost's
static thread_local qword g_srch = 0;
static std::atomic<long> g_srch_dev{0}, g_srch_one{0};     // candidates costed so, and one by one
static bool DevCosts(const std::vector<BankCfg>& c, const byte* d, uint n, const Tree& tr, uint steps, std::vector<double>& z) {
  if( !OnDev([&](BankCl* D) { return D->SrchCosts(g_srch, c, d, n, tr, steps, z.data()); }) ) { g_srch_one += long(c.size()); return false; }
  g_srch_dev += long(c.size());
  static const bool chk = getenv("GSTT2_CL_SRCHCHK") && atoi(getenv("GSTT2_CL_SRCHCHK"))>0;
  if( chk ) for( size_t k = 0; k<c.size(); k++ ) {
    double y = 0;
    if( DevCost(c[k], d, n, tr, steps, y) && y!=z[k] ) say("gstt2: the device's search: candidate %zu of %zu (%zu contexts) costs %.4f, DevCost %.4f\n", k, c.size(), c[k].ctx.size(), z[k], y);
  }
  return true;
}
// all of them by the device, at once or one after another; how many it did
static size_t DevCostAll(const std::vector<BankCfg>& c, const byte* d, uint n, const Tree& tr, uint steps, std::vector<double>& z) {
  z.assign(c.size(), 0);
  if( DevCosts(c, d, n, tr, steps, z) ) return c.size();
  size_t k = 0;
  for( ; k<c.size(); k++ ) {
    g_went.from = double(k)/c.size(); g_went.of = 1.0/c.size();
    if( !DevCost(c[k], d, n, tr, steps, z[k]) ) break;
  }
  return k;
}
// The decoder's time grows with the contexts and with the mixer's width
// (2K+3 inputs, padded to 16): the search charges every change for it, so a
// context stays only if it gains more than it costs in speed.
static double SpeedUnits(size_t K) { return double(K)+MixInputs(int(K))/4.0; }
#include "team.inc"
// the costs of several configurations of the same lanes, by the device or
// together on the host, by B (made when needed), or by all of several
static std::vector<double> BankCosts(const std::vector<BankCfg>& c, const byte* d, uint n, const Tree& tr, Pool& pool, uint steps, std::unique_ptr<Bank>& B) {
  if( g_team ) return g_team->Costs(c, d, n, tr, pool, steps, B);
  std::vector<double> z;
  const size_t k = DevCostAll(c, d, n, tr, steps, z);
  if( k<c.size() ) {
    if( !B ) B.reset(new Bank(n, c[k], tr, pool));
    const std::vector<double> h = B->Costs(d, &c[k], int(c.size()-k), steps);
    std::copy(h.begin(), h.end(), z.begin()+k);
  }
  return z;
}

// A device's kernels have room for SEARCH_MAXC contexts at their faster size
enum { SEARCH_MAXC = 22 };
static const double g_tax = 0.001;         // per unit, of the sample's size
static const double g_halve = 0.03;        // what halving the lanes, and so a device's speed, has to gain

// The first layer's rate for lanes that advance B bytes an epoch.  A weight
// row steps by the rate times its gradients' sum over the square root of its
// uses, so where they agree the step grows with the root of the epoch.  The
// candidate sets' rates are for the defaults' 1,312 lanes of 8 bytes: past
// them it overshoots, and the rate falls by as much
static int EpochRate(double lr, uint lanes, int B) {
  const double n = double(lanes)*B, n0 = 1312*8;
  return std::max(2, int(lr*(n>n0 ? sqrt(n0/n) : 1)+0.5));
}

// Picks the contexts and rates: the candidate sets on a sample (the first
// quarter of every lane), the best one's rate against two low ones, then
// rounds of single changes (a pool context added, a context but o1 and o2
// removed, the rate): the best is applied, then each other removal that
// gained on its own, kept if it still gains.  At -C's cap a context is added
// only in place of another.  Last, one of the layers' rates.
static BankCfg ChooseBank(const byte* d, uint n, uint csize, const Tree& tr, const Opt& O, Pool& pool) {
  const double t0 = wall();
  g_srch++;
  struct End { ~End() { if( g_bankcl ) g_bankcl->SrchEnd(); if( g_team ) g_team->SearchEnd(); } } end;
  BankCfg base;
  base.csize = csize;
  base.B = O.epoch;
  base.gt = O.gt; base.gn = O.gn;
  base.R = FindRecord(d, n);
  base.tb = std::min(18, ilog2up(qword(n)*2)+1);
  const uint steps = std::max(std::min(csize, 512u), csize/4);
  std::unique_ptr<Bank> B;
  std::vector<BankCfg> cand;
  auto add = [&](const std::string& s, int lr, int lr2) { BankCfg c = base; c.ctx = Ctxs(s.c_str()); c.lr = EpochRate(lr, NChunks(n, csize), base.B); c.lr2 = lr2; cand.push_back(c); };
  const double ts = TextScore(d, n);
  if( ts>0.6 ) add(kText, 18, 8);
  add(kBin, 22, 8);
  if( base.R ) { add(std::string(kBin)+kRec, 12, 8); add(std::string(kBin)+kRec+kImg, 12, 8); }
  if( ts<=0.6 && ts>0.3 ) add(kText, 18, 8);
  const qword cu = StepBytes(n, csize, std::min(steps, std::min(csize, n)));   // a configuration's bytes
  g_prog.Step("context search", cand.size()*cu, true);
  const std::vector<double> cost = BankCosts(cand, d, n, tr, pool, steps, B);
  int bi = 0;
  for( size_t k = 1; k<cand.size(); k++ ) if( cost[k]<cost[bi] ) bi = int(k);
  BankCfg best = cand[bi];
  const double tax = g_tax*cost[bi];
  auto score = [&](const BankCfg& c, double z) { return z+tax*SpeedUnits(c.ctx.size()); };
  double bc = score(best, cost[bi]);
  if( O.verbose ) vsay("  contexts: %zu candidate sets, best %.0f B on the sample (record %u), %.1fs\n", cand.size(), cost[bi], base.R, wall()-t0);
  // the best of other rates, {lr, lr2}
  auto rates = [&](const char* step, std::initializer_list<std::pair<int, int>> L) {
    std::vector<BankCfg> cs;
    for( auto& r : L ) if( r.first!=best.lr || r.second!=best.lr2 ) { BankCfg c = best; c.lr = std::max(2, std::min(255, r.first)); c.lr2 = r.second; cs.push_back(c); }
    g_prog.Step(step, cs.size()*cu, true);
    const std::vector<double> z = BankCosts(cs, d, n, tr, pool, steps, B);
    size_t j = 0;
    for( size_t k = 1; k<cs.size(); k++ ) if( score(cs[k], z[k])<score(cs[j], z[j]) ) j = k;
    if( !cs.empty() && score(cs[j], z[j])<bc*0.9995 ) { bc = score(cs[j], z[j]); best = cs[j]; }
  };
  // Where nearly every bit is certain (long runs of zeros) the mixer
  // overshoots at any usual rate, and the contexts' costs would be noise
  const int lr0 = best.lr;
  rates("context search, low rates", {{lr0/3, best.lr2}, {2, best.lr2}});
  // -C: down to that many, the one that costs least first (o1 and o2 stay)
  const size_t cap = O.maxctx ? O.maxctx : SEARCH_MAXC;
  while( best.ctx.size()>cap ) {
    std::vector<BankCfg> cs;
    for( size_t k = 2; k<best.ctx.size(); k++ ) { BankCfg c = best; c.ctx.erase(c.ctx.begin()+k); cs.push_back(c); }
    g_prog.Step("context search, fewer", cs.size()*cu, true);
    const std::vector<double> cc = BankCosts(cs, d, n, tr, pool, steps, B);
    // half the excess (rounded up) at once: the removals that cost least.
    // As one at a time: the same contexts in 4 MB of enwik8 (5 segments),
    // book1 and wcc386, f05_200.bmp's bank 10 bytes larger; 42 runs instead
    // of 125 from 18 to 8 contexts, 25 instead of 34 from 12
    const size_t drop = (best.ctx.size()-cap+1)/2;
    if( drop==1 ) {
      const size_t j = size_t(std::min_element(cc.begin(), cc.end())-cc.begin());
      best = cs[j];
      bc = score(best, cc[j]);
      continue;
    }
    std::vector<size_t> ord(cc.size());
    for( size_t k = 0; k<ord.size(); k++ ) ord[k] = k;
    std::stable_sort(ord.begin(), ord.end(), [&](size_t a, size_t b) { return cc[a]<cc[b]; });
    std::vector<byte> gone;
    for( size_t k = 0; k<drop; k++ ) gone.push_back(best.ctx[ord[k]+2]);
    best.ctx.erase(std::remove_if(best.ctx.begin(), best.ctx.end(), [&](byte x) { return std::find(gone.begin(), gone.end(), x)!=gone.end(); }), best.ctx.end());
  }
  // fewer inputs overshoot less: the usual rates again
  if( best.lr<lr0 ) rates("context search, usual rates", {{lr0, best.lr2}, {int(sqrt(double(lr0)*best.lr)+0.5), best.lr2}});
  if( O.verbose && O.maxctx ) vsay("  contexts, at most %u: %.0f B on the sample, %.1fs\n", O.maxctx, bc-tax*SpeedUnits(best.ctx.size()), wall()-t0);
  for( int round = 0; round<O.search; round++ ) {
    struct Chg { int add, del, lr; };            // a pool context added, one removed, a rate
    std::vector<Chg> ch;
    // at -C's cap an add is a swap (at SEARCH_MAXC without -C, no add: the
    // follow-up removals below would see fewer of the changes that gained)
    const bool full = O.maxctx && best.ctx.size()>=cap;
    for( int k = 0; k<BK_POOL && (best.ctx.size()<cap || full); k++ ) {
      if( std::find(best.ctx.begin(), best.ctx.end(), byte(k))!=best.ctx.end() ) continue;
      if( base.R || !(CtxUses(k, F_R) || CtxUses(k, F_RP)) ) ch.push_back({k, -1, 0});
    }
    if( best.ctx.size()>6 ) for( size_t k = 2; k<best.ctx.size(); k++ ) ch.push_back({-1, best.ctx[k], 0});
    for( int lr : {best.lr*2/3, best.lr*3/2} ) if( lr>=2 && lr<=255 ) ch.push_back({-1, -1, lr});
    auto apply = [&](BankCfg c, const Chg& x) -> BankCfg {
      if( x.add>=0 ) c.ctx.push_back(byte(x.add));
      else if( x.del>=0 ) c.ctx.erase(std::find(c.ctx.begin(), c.ctx.end(), byte(x.del)));
      else c.lr = x.lr;
      return c;
    };
    std::vector<BankCfg> cs;
    for( auto& x : ch ) cs.push_back(apply(best, x));
    g_prog.Step(("context search, round "+std::to_string(round+1)).c_str(), cs.size()*cu, true);
    std::vector<double> cc = BankCosts(cs, d, n, tr, pool, steps, B);
    for( size_t k = 0; k<cc.size(); k++ ) cc[k] = score(cs[k], cc[k]);
    std::vector<int> ord(ch.size());
    for( size_t k = 0; k<ord.size(); k++ ) ord[k] = int(k);
    std::sort(ord.begin(), ord.end(), [&](int a, int b) { return cc[a]<cc[b]; });
    // the best change within the cap; at the cap, the two best adds, each
    // with the removal (not of o1, o2 or itself) that costs least
    BankCfg nb = best;
    double nc = 1e300;
    for( int j : ord ) if( !full || ch[j].add<0 ) { nb = apply(best, ch[j]); nc = cc[j]; break; }
    for( size_t j = 0, tried = 0; full && j<ord.size() && tried<2; j++ ) {
      if( ch[ord[j]].add<0 ) continue;
      tried++;
      const BankCfg c1 = apply(best, ch[ord[j]]);
      std::vector<BankCfg> c2;
      for( size_t k = 2; k+1<c1.ctx.size(); k++ ) { BankCfg c = c1; c.ctx.erase(c.ctx.begin()+k); c2.push_back(c); }
      g_prog.Grow(c2.size()*cu);
      const std::vector<double> z2 = BankCosts(c2, d, n, tr, pool, steps, B);
      for( size_t k = 0; k<z2.size(); k++ ) { const double z = score(c2[k], z2[k]); if( z<nc ) { nc = z; nb = c2[k]; } }
    }
    if( nc>=bc*0.9995 ) break;
    const double bc0 = bc;
    best = nb;
    bc = nc;
    for( size_t j = 0; j<ord.size() && j<=8 && cc[ord[j]]<bc0; j++ ) {
      if( ch[ord[j]].del<0 || best.ctx.size()<=6 ) continue;   // more removals only
      if( std::find(best.ctx.begin(), best.ctx.end(), byte(ch[ord[j]].del))==best.ctx.end() ) continue;
      const BankCfg c = apply(best, ch[ord[j]]);
      g_prog.Grow(cu);
      const double z = score(c, BankCosts({c}, d, n, tr, pool, steps, B)[0]);
      if( z<bc ) { best = c; bc = z; }
    }
    if( O.verbose ) vsay("  contexts, round %d: %.0f B on the sample, %zu contexts, %.1fs\n", round+1, bc-tax*SpeedUnits(best.ctx.size()), best.ctx.size(), wall()-t0);
  }
  rates("context search, rates", {{best.lr*2/3, best.lr2}, {best.lr*3/2, best.lr2}, {best.lr, 2}, {best.lr, 16}});
  if( O.verbose ) vsay("  rates %d and %d: %.0f B on the sample, %.1fs\n", best.lr, best.lr2, bc-tax*SpeedUnits(best.ctx.size()), wall()-t0);
  g_st.search_s += wall()-t0;
  return best;
}

// ---------------------------------------------------------------------------
// The segment header: alphabet mask and lane lengths, one bit stream
// ---------------------------------------------------------------------------
static void CodeMask(BitIO& io, byte* mask) {
  ABit m[2][3];
  int prev = 0;
  for( int c = 0; c<256; c++ ) { mask[c] = byte(io.Bit(m[prev][c<32 ? 0 : c<128 ? 1 : 2], mask[c])); prev = mask[c]; }
}

// model: the network's bytes, empty without one
static void PutBank(Wr& w, const BankCfg& c, const byte* mask, const std::vector<byte>& model, const std::vector<std::vector<byte>>& lanes) {
  w.var(c.csize);
  w.u8(byte((model.empty() ? 0 : 1)|c.gt<<1|c.gn<<5|(c.wide ? 1<<7 : 0)));
  w.u8(byte(c.lr)); w.u8(byte(c.lr2)); w.u8(byte(c.tb)); w.u8(byte(c.B)); w.var(c.R);
  w.u8(byte(c.ctx.size()));
  for( byte k : c.ctx ) w.u8(k);
  uint lo = ~0u, hi = 0;
  for( auto& l : lanes ) { lo = std::min(lo, uint(l.size())); hi = std::max(hi, uint(l.size())); }
  std::vector<byte> hs;
  Encoder e;
  e.Start(&hs);
  BitIO io;
  io.e = &e;
  byte m[256];
  memcpy(m, mask, 256);
  CodeMask(io, m);
  const int nb = ilog2up(hi-lo+1);
  for( auto& l : lanes ) io.Raws(uint(l.size())-lo, nb);
  e.Finish();
  w.var(lo); w.var(hi-lo);
  w.var(hs.size());
  w.put(hs);
  w.put(model);
  for( auto& l : lanes ) w.put(l);
}

// The bank's record of a segment: its p of every coded bit, from one pass
// (the device's or the host's).  The coder needs nothing else: without a
// network a bit is coded with p, with one with the network's final
// probability from st[p >> 4], exactly as a coding pass of the bank would.
// A device's record has to begin as the host's does: a compiler's error
// shows in the first bytes.
static bool SameRecord(const BankCfg& c, const byte* d, uint n, const Tree& tr, Pool& pool, const std::vector<word>& rec) {
  const uint steps = 64, cs = c.csize, nl = NChunks(n, cs);
  std::vector<word> h(size_t(n)*8, 0);
  Bank B(n, c, tr, pool);
  B.prog = false;
  B.Costs(d, &c, 1, steps, h.data());
  for( uint b = 0; b<nl; b++ ) {
    const uint i0 = b*cs, m = std::min(steps, std::min(cs, n-i0));
    for( uint t = 0; t<m; t++ ) for( int bt = 0, c0 = 1; bt<8; bt++ ) {
      const size_t k = size_t(i0+t)*8+bt;
      if( tr.id[c0]>=0 && h[k]!=rec[k] ) return false;
      c0 = c0*2+((d[i0+t]>>(7-bt))&1);
    }
  }
  return true;
}

// SameRecord on a thread of its own (with its own two), while the device
// goes on: a segment's record is used by its trainer at once, but only its
// coding needs it to be right (Settle).  One at a time: a check holds the
// tables of a bank
struct RecCheck;
static RecCheck* g_lastchk = 0;
struct RecCheck {
  std::thread th;
  bool same = false;
  void Join() { if( th.joinable() ) th.join(); }
  ~RecCheck() { Join(); if( g_lastchk==this ) g_lastchk = 0; }
};
static void StartCheck(std::unique_ptr<RecCheck>& k, const BankCfg& c, const byte* d, uint n, const Tree& tr, const std::vector<word>& rec) {
  if( g_lastchk ) g_lastchk->Join();
  k.reset(new RecCheck);
  RecCheck* x = k.get();
  g_lastchk = x;
  x->th = std::thread([x, c, d, n, tr, &rec] {
    Pool p;
    p.Init(2);
    x->same = SameRecord(c, d, n, tr, p, rec);
  });
}

// lanes a..a+m-1 of the segment (m at most 8) from its record, with the
// network or without
static void CodeLanes(const std::vector<word>& rec, const byte* d, uint n, uint cs, const Tree& tr, const NetInt* net, int a, int m,
                      std::vector<std::vector<byte>>& out) {
  enum { LC = 8 };
  const BTabs& T = Tb();
  Encoder enc[LC];
  NetLane ns[LC];
  uint len[LC];
  for( int k = 0; k<m; k++ ) {
    enc[k].Start(&out[a+k]);
    if( net ) net->Start(ns[k]);
    len[k] = std::min(cs, n-uint(a+k)*cs);
  }
  for( uint t = 0; t<len[0]; t++ ) {
    NetLane* sl[LC];
    int sy[LC], nb = 0;
    for( int k = 0; k<m && t<len[k]; k++ ) {
      const uint i = uint(a+k)*cs+t, y = d[i];
      for( int bt = 0, c0 = 1; bt<8; bt++ ) {
        const int bit = (y>>(7-bt))&1, id = tr.id[c0];
        if( id>=0 ) {
          uint p = rec[size_t(i)*8+bt];
          if( net ) p = T.sq[ST_FLIM+NetInt::Final(T.st[p>>4], ns[k].g, net->Node(ns[k], id))];
          enc[k].Code(bit, p);
        }
        c0 = c0*2+bit;
      }
      if( net ) { sl[nb] = &ns[k]; sy[nb++] = tr.sym[y]; }
    }
    if( nb ) net->StepN(sl, sy, nb);
  }
  for( int k = 0; k<m; k++ ) enc[k].Finish();
}

// The device's coding pass with a network, unless one of its streams has
// differed from the host's: the device codes all lanes, the host the first
// eight and the last eight again, which have to be the same
static bool g_nonr = false;
static bool DevCodeNet(const BankCfg& c, const std::vector<word>& rec, const byte* d, uint n, const Tree& tr, const NetInt& net,
                       std::vector<std::vector<byte>>& out) {
  if( g_nonr || g_team || !OnDev([&](BankCl* D) { return D->CodeNet(c, d, n, tr, net, rec.data(), out); }) ) return false;
  const int nl = int(NChunks(n, c.csize));
  std::vector<std::vector<byte>> h(nl);
  for( int a : {0, std::max(0, nl-8)} ) {
    const int m = std::min(8, nl-a);
    CodeLanes(rec, d, n, c.csize, tr, &net, a, m, h);
    for( int k = a; k<a+m; k++ ) if( h[k]!=out[k] ) {
      say("gstt2: opencl: the device's coding with the network differs from the host's: the host codes instead\n");
      g_nonr = true;
      return false;
    }
  }
  return true;
}

// the lanes' streams of the segment from its record, with the network or
// without (by the device if it can: c); their total size
static size_t CodeRecord(const std::vector<word>& rec, const byte* d, uint n, uint cs, const Tree& tr, const NetInt* net,
                         Pool& pool, std::vector<std::vector<byte>>& out, const char* step, const BankCfg* c = 0) {
  g_prog.Step(step, n, true);
  const int nl = int(NChunks(n, cs)), LC = 8, nc = (nl+LC-1)/LC;
  if( net && c && DevCodeNet(*c, rec, d, n, tr, *net, out) ) g_prog.Add(n);
  else {
    out.assign(nl, std::vector<byte>());
    pool.Run(nc, [&](int q, int) {
      const int a = q*LC, m = std::min(nl, a+LC)-a;
      CodeLanes(rec, d, n, cs, tr, net, a, m, out);
      qword bytes = 0;
      for( int k = 0; k<m; k++ ) bytes += std::min(cs, n-uint(a+k)*cs);
      g_prog.Add(bytes);
    });
  }
  size_t s = 0;
  for( auto& l : out ) s += l.size();
  return s;
}

// a segment's n bytes of code, as far as there is no decoding in it: the
// header, where the model and the lanes' streams are
static void ParseBank(Rd& r, DecJob& j) {
  BankCfg& c = j.c;
  const uint n = j.n;
  const qword cs = r.var();
  if( !cs || cs>n ) die("corrupt segment header");
  c.csize = uint(cs);
  const int flags = int(r.u8());
  c.gt = (flags>>1)&15; c.gn = (flags>>5)&3; c.wide = flags>>7;
  c.lr = int(r.u8()); c.lr2 = int(r.u8()); c.tb = int(r.u8()); c.B = int(r.u8());
  const qword R = r.var();
  const int K = int(r.u8());
  if( c.gt>9 || (c.gt && (128<<c.gt<<c.gn)>65536) || c.tb<1 || c.tb>20 || c.B<1 || c.B>BK_MAXB || (c.B&(c.B-1)) || R>(1u<<20) || K<6 || K>BK_MAXC ) die("corrupt segment header");
  c.R = uint(R);
  for( int k = 0; k<K; k++ ) { const int x = int(r.u8()); if( x>=BK_POOL || std::find(c.ctx.begin(), c.ctx.end(), byte(x))!=c.ctx.end() ) die("corrupt segment header"); c.ctx.push_back(byte(x)); }
  const uint nl = NChunks(n, c.csize);
  if( nl>BK_MAXLANES || TableBytes(c, int(nl))>BK_MAXTAB ) die("corrupt segment header");
  // (the byte after the one a record of 1 back is the one to be decoded)
  for( byte x : c.ctx ) if( R==1 && strstr(kPool[x], "r1,-1") ) die("corrupt segment header");
  const qword lo = r.var(), span = r.var();
  const size_t hl = size_t(r.var());
  const byte* hp = r.take(hl);
  if( span>=(1u<<30) || lo>=(1u<<30) ) die("corrupt segment header");
  Decoder hd;
  hd.Start(hp, hp+hl);
  BitIO io;
  io.d = &hd;
  byte mask[256] = {};
  CodeMask(io, mask);
  const int nb = ilog2up(span+1);
  j.len.resize(nl);
  for( auto& l : j.len ) { l = uint(lo)+io.Raws(0, nb); if( l>lo+span ) die("corrupt segment header"); }
  j.tr.Build(mask);
  if( !j.tr.A ) die("corrupt segment header");
  if( flags&1 ) { j.mp = r.p; NetInt::Skip(r); j.me = r.p; }
  if( !j.tr.nn ) {                               // one symbol: nothing coded
    for( j.fill = 0; j.fill<255 && !mask[j.fill]; ) j.fill++;
  }
  size_t tot = 0;
  for( uint l : j.len ) tot += l;
  j.code = r.take(tot);
}
// its network
static void ParseNet(DecJob& j) {
  if( !j.mp ) return;
  NetShape sh;
  sh.A = j.tr.A; sh.nn = j.tr.nn;
  Rd r(j.mp, j.me);
  j.net.reset(new NetInt);
  if( !j.net->Read(r, sh) ) die("corrupt model");
}
// a segment that needs no backend
static bool Trivial(const DecJob& j) { return j.raw || j.fill>=0 || !j.n; }
static void DoTrivial(DecJob& j) {
  j.d.assign(j.n, byte(j.fill));
  if( j.raw && j.n ) memcpy(j.d.data(), j.raw, j.n);
  g_prog.Add(j.n);
}
static void ParseSegment(Rd& r, DecJob& j) {
  if( (j.mode&15)==MODE_BANK ) ParseBank(r, j);
  else j.raw = r.take(j.n);
}

// ---------------------------------------------------------------------------
// Segments
// ---------------------------------------------------------------------------
// Starts (ENCODER_PLAN.md 4.4 a), by the segment's class (0 text, 1 x86 code,
// 2 other): the network of the first segment of 1 MiB or more whose network
// was trained in full and not given up.  The class's later segments
// fine-tune from it (40 epochs: smaller than 80 from scratch), all from the
// same one, so that they could train at once.  A start from a file (-w)
// holds until then.  g_full: the last network trained in full (-N)
enum { START_MIN = 1<<20 };
static NetStart g_start[3], g_full;
#include "starts.inc"
// a start of kStarts (tools/mkstarts.py): base64 of the -N file's header
// and its weights in blocks of 64 bytes, each with a power of two
static bool Builtin(const char* const* t, NetStart& s) {
  static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::vector<byte> p;
  uint acc = 0;
  int bits = 0;
  for( ; *t; t++ ) for( const char* c = *t; *c && *c!='='; c++ ) {
    const char* f = strchr(A, *c);
    if( !f ) return false;
    acc = acc<<6|uint(f-A); bits += 6;
    if( bits>=8 ) { bits -= 8; p.push_back(byte(acc>>bits)); }
  }
  if( p.size()<8 || memcmp(p.data(), "GSQ1", 4) ) return false;
  Rd r(p.data()+4, p.data()+p.size());
  r.var(); r.var(); r.var(); r.need(257+256); r.p += 257+256;
  Wr o;
  o.put(std::vector<byte>{'G', 'S', 'N', '1'}); o.put(p.data()+4, size_t(r.p-p.data()-4));
  for( qword n = r.var(), i = 0; i<n; ) {
    const int sc = int(r.u8())-128;
    for( qword k = std::min<qword>(64, n-i); k--; i++ ) {
      const float x = ldexpf(float(int8_t(r.u8())), sc);
      uint u; memcpy(&u, &x, 4); for( int j = 0; j<4; j++ ) o.u8(byte(u>>(8*j)));
    }
  }
  return r.p==r.e && s.FromBytes(o.b);
}
static int SegClass(const byte* d, uint n, int flags) { return flags&MODE_X86 ? 1 : TextScore(d, n)>0.6 ? 0 : 2; }
// the starts as a relaunched process gets them (relaunch.inc)
static void PutStarts(Wr& w) {
  for( const NetStart* s : {&g_start[0], &g_start[1], &g_start[2], &g_full} ) {
    const std::vector<byte> b = s->Empty() ? std::vector<byte>() : s->Bytes();
    w.var(b.size()); w.put(b); w.u8(s->given); w.var(s->from.size()); w.put(s->from.data(), s->from.size());
  }
}
static void GetStarts(Rd& r) {
  for( NetStart* s : {&g_start[0], &g_start[1], &g_start[2], &g_full} ) {
    const size_t n = size_t(r.var());
    const byte* p = r.take(n);
    *s = NetStart();
    if( n && !s->FromBytes(std::vector<byte>(p, p+n)) ) die("internal: a start does not read back");
    s->given = r.u8()!=0;
    const size_t m = size_t(r.var());
    const byte* q = r.take(m);
    s->from.assign((const char*)q, m);
  }
}

typedef std::vector<std::vector<byte>> Files;
static std::vector<byte> Gather(const std::vector<Piece>& runs, const Files& files) {
  std::vector<byte> d;
  for( auto& p : runs ) d.insert(d.end(), files[p.file].begin()+p.off, files[p.file].begin()+p.off+p.len);
  return d;
}

// the n bytes of a segment, by the host
static std::vector<byte> DecodeSegment(Rd& r, int mode, uint n, Pool& pool) {
  DecJob j;
  j.mode = mode; j.n = n;
  ParseSegment(r, j);
  ParseNet(j);
  if( Trivial(j) ) DoTrivial(j);
  else { j.d.resize(n); Bank(n, j.c, j.tr, pool).Decode(j.d.data(), j.c, j.net.get(), j.code, j.len); }
  if( mode&MODE_X86 ) X86Transform(j.d.data(), n, -1);
  return std::move(j.d);
}

// A segment on its way through the encoder: prepared (its bank pass and
// record, its trainer set up), trained (in a batch with others, on the
// device), finished (coded, verified and written, in order).  Its -v lines
// wait in log while an earlier segment's are shown
struct SegJob {
  int si = 0, ns = 0;
  const std::vector<Piece>* runs = 0;
  std::vector<byte> d;                           // its bytes (x86: transformed)
  uint n = 0;
  int flags = 0, cls = 0;
  byte mask[256] = {};
  BankCfg cfg;
  std::vector<word> rec;                         // the bank pass's record, while the network may need it
  double est = 0;                                // the bank's cost
  std::vector<std::vector<byte>> lanes;          // the bank's code, once coded
  std::unique_ptr<NetTrainer> T;                 // none: the bank alone, coded
  std::unique_ptr<RecCheck> chk;                 // the device's record, while the host checks it
  const NetStart* from = 0;                      // the start it trains from (once in a batch)
  bool from_given = false;
  std::string log;
  bool live = true;

  void Say(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if( live ) g_prog.Say(fmt, ap);
    else { char b[512]; vsnprintf(b, sizeof(b), fmt, ap); log += b; }
    va_end(ap);
  }
  void Live() {                                  // its lines from now on to stderr, the waiting ones first
    if( live ) return;
    live = true;
    if( !log.empty() ) say("%s", log.c_str());
    std::string().swap(log);
    if( T ) T->log = 0;
  }
};

// the segment's record once its check is done: the host's if the device's
// differed (its trainer had the device's: a network the decoder runs as well)
static void Settle(SegJob& j, Pool& pool) {
  if( !j.chk ) return;
  j.chk->Join();
  const bool same = j.chk->same;
  j.chk.reset();
  if( same ) return;
  DropDev("the device's bank pass differs from the host's");
  Tree tr;
  tr.Build(j.mask);
  Bank B(j.n, j.cfg, tr, pool);
  B.prog = false;
  j.est = B.Costs(j.d.data(), &j.cfg, 1, ~0u, j.rec.data())[0];
}

// a segment's bank: the search, the bank pass and its record; the bank alone
// is coded at once, a network's trainer is set up (from its start: Admit)
static void PrepSegment(SegJob& j, const std::vector<Piece>& runs, const Files& files, const Opt& O, Pool& pool, int si, int ns, bool live) {
  j.si = si; j.ns = ns; j.runs = &runs; j.live = live;
  g_prog.Segment(si, ns);
  NewSegment(si);
  j.d = Gather(runs, files);
  const uint n = j.n = uint(j.d.size());
  const byte* d = j.d.data();
  if( O.x86 ) {
    const uint nb = X86Detect(j.d.data(), n);
    if( O.x86==1 || nb ) {
      X86Transform(j.d.data(), n, 1);
      j.flags = MODE_X86;
      if( O.verbose ) j.Say("segment %d/%d: x86 code, %u shared branch targets: transformed\n", si+1, ns, nb);
    }
  }
  if( O.verbose ) j.Say("segment %d/%d: %u bytes in %zu run(s)\n", si+1, ns, n, runs.size());
  j.cls = SegClass(d, n, j.flags);
  for( uint i = 0; i<n; i++ ) j.mask[d[i]] = 1;
  Tree tr;
  tr.Build(j.mask);
  // -l N (1312): up to N lanes of 2 KB or more, for a device that runs N at
  // once; -l 0: 256, more of 4 KB in large segments, fewer of 2 KB in small
  // ones.  A device is fast with many, the models learn faster with few
  const uint big = O.lanes ? std::min(O.lanes, n/2048) : std::min(uint(BK_MAXLANES), n/4096);
  const uint want = O.csize ? O.csize : NChunks(n, std::max(1u, std::max(std::min(256u, n/2048), big)));
  uint csize = std::min(n, std::max(want, NChunks(n, BK_MAXLANES)));
  if( !tr.nn ) {                               // one symbol: the header says it all
    j.lanes.resize(NChunks(n, csize));
    j.cfg.csize = csize; j.cfg.ctx = Ctxs(kBin); j.cfg.tb = 10;
    return;
  }
  g_vlog = j.live ? 0 : &j.log;
  BankCfg cfg = ChooseBank(d, n, csize, tr, O, pool);
  g_vlog = 0;
  // the coding pass gets larger tables than the search
  cfg.tb = std::min(n>(1u<<20) ? 20 : 19, ilog2up(qword(n))+1);
  // the one pass of the bank: its cost, and its record, from which the
  // trainer takes its st and the coder its probabilities
  const bool try_net = O.net && n>=O.min_net;
  std::vector<word>& rec = j.rec;
  double t0 = wall();
  // (the device's record is checked once, that of the configuration kept)
  auto run = [&](const BankCfg& c, std::vector<word>& r, bool& dev) {
    const uint nl = NChunks(n, c.csize);
    g_prog.Step(nl==NChunks(n, csize) ? "bank pass" : ("bank pass, "+std::to_string(nl)+" lanes").c_str(), n, true);
    double z;
    if( g_team ) return g_team->Pass(c, d, n, tr, pool, r, dev);
    r.assign(size_t(n)*8, 0);
    dev = DevCost(c, d, n, tr, ~0u, z, r.data());
    if( !dev ) z = Bank(n, c, tr, pool).Costs(d, &c, 1, ~0u, r.data())[0];
    return z;
  };
  auto fit = [&](BankCfg& c) { while( TableBytes(c, int(NChunks(n, c.csize)))>BK_MAXTAB ) c.tb--; };
  fit(cfg);
  bool dev = false;
  double est = run(cfg, rec, dev);
  // half the lanes if that gains much (images); a device needs about 100 to
  // be busy
  if( !O.csize ) while( NChunks(n, cfg.csize)/2>=(n<(1u<<18) ? 16u : 96u) ) {
    BankCfg c = cfg;
    c.csize = NChunks(n, NChunks(n, cfg.csize)/2);
    c.lr = std::min(255, int(c.lr*double(EpochRate(1000, NChunks(n, c.csize), c.B))/EpochRate(1000, NChunks(n, cfg.csize), c.B)+0.5));      // (a byte of the header)
    fit(c);
    std::vector<word> r;
    bool dv = false;
    const double z = run(c, r, dv);
    if( z>est*(1-g_halve) ) break;
    cfg = c; est = z; rec.swap(r); dev = dv;
  }
  csize = cfg.csize;
  j.cfg = cfg;
  j.lanes.resize(NChunks(n, csize));
  if( dev ) StartCheck(j.chk, cfg, d, n, tr, rec);
  const double bank_s = wall()-t0;
  g_st.bank_s += bank_s;
  if( !try_net ) {
    j.est = est;
    Settle(j, pool);
    est = j.est;
    t0 = wall();
    est = double(CodeRecord(rec, d, n, csize, tr, 0, pool, j.lanes, "coding"));
    std::vector<word>().swap(rec);
    g_st.code_s += wall()-t0;
  }
  j.est = est;
  const int nl = int(NChunks(n, csize));
  if( O.verbose ) j.Say("  bank: %zu contexts, %d lanes of %u, %.0f B (%.4f bpc), %.1fs\n", cfg.ctx.size(), nl, csize, est, est*8/n, bank_s);
  if( O.verbose>1 ) {
    std::string l;
    for( int k : cfg.ctx ) l += std::string(" ")+kPool[k];
    j.Say("  contexts:%s (R %u, lr %d, %d)\n", l.c_str(), cfg.R, cfg.lr, cfg.lr2);
  }
  if( try_net ) {
    NetOpt no = O.no;
    no.verbose = O.verbose;
    j.T.reset(new NetTrainer(pool));
    j.T->Setup(no, d, n, csize, rec.data(), tr);
    j.T->log = j.live ? 0 : &j.log;
    if( O.net!=1 ) j.T->give_up = est;
  }
}
// the start a segment's network would train from now, if any
static const NetStart* StartOf(const SegJob& j, const Opt& O) {
  const NetStart& s0 = g_start[j.cls];
  return O.ft && !s0.Empty() && s0.h==O.no.h && s0.e==O.no.e ? &s0 : 0;
}
// a segment's trainer joins a batch: from its start, a fine-tune
static void Admit(SegJob& j, const Opt& O) {
  NetTrainer& T = *j.T;
  j.from = StartOf(j, O);
  j.from_given = j.from && j.from->given;
  if( j.from ) { T.o.Tune(O.ft, T.nw*T.ns); T.Load(*j.from); }
  if( O.verbose ) j.Say("  network h%d e%d: %d nodes, %d epochs of %d windows (%d steps), rate %.4f%s\n", T.o.h, T.o.e, T.sh.nn,
                        T.o.epochs, T.nw, T.nw*T.ns, T.o.lr, j.from ? (", from "+j.from->from).c_str() : "");
}

// The host trains a batch's networks: a queue of their jobs, a lane group's
// window or a step group's update each, that every thread takes from until
// all are trained.  A network has only nb jobs at a time (four windows of
// about a millisecond), so those with the most work left go first: they end
// together, and no thread runs out before that.  (Teams of threads, each
// with a network, left the threads of the short segments idle: 15% of
// enwik8's training on 16 threads.)
struct TrainQueue {
  struct Run { NetTrainer* T; int next = 0, end = 0, left = 0; };
  std::vector<Run> R;
  std::mutex mx;
  std::condition_variable cv;
  std::atomic<int> ready{0}, live{0};            // jobs to take, networks to train
  TrainShare* share = 0;                         // the devices that may train the same
  int started = 0, spinning = 0, asleep = 0;

  // a job of the network with the most work left; of the thread's last one
  // while that is within an epoch of it: its weights are in the cache
  int Pick(int last) const {
    int b = -1;
    long bl = -1;
    for( int k = 0; k<int(R.size()); k++ ) if( R[k].next<R[k].end ) {
      const NetTrainer& T = *R[k].T;
      const long l = T.HostLeft()+(k==last ? long(T.nw)*T.ng : 0);
      if( l>bl ) { bl = l; b = k; }
    }
    return b;
  }
  // the next phase of network k, by the thread that ended the last one
  void Advance(int k, std::unique_lock<std::mutex>& l) {
    Run& r = R[k];
    l.unlock();
    // (a network that a device trains instead ends here)
    const bool go = !share || share->HostAt(k, r.T->hr.it);
    const int n = go ? r.T->HostNext() : 0;
    if( !n ) { r.T->Release(); if( share ) { share->Through(k); if( go ) share->Won(0, k); } }
    l.lock();
    r.next = 0; r.end = r.left = n;
    ready += n;
    if( !n && --live==0 ) { cv.notify_all(); return; }
    // this thread takes one, the waiting ones that spin the next
    for( int w = std::min(asleep, n-1-spinning); w>0; w-- ) cv.notify_one();
  }
  void Work() {
    std::unique_lock<std::mutex> l(mx);
    int last = -1;
    while( live ) {
      if( started<int(R.size()) ) { Advance(started++, l); continue; }
      const int k = Pick(last);
      if( k<0 ) {
        // (while a device does a part of the steps, the last thread waits for it)
        const bool far = ++spinning<=4 && share && share->helped;
        l.unlock();
        SpinFor([&] { return ready || !live; }, far);
        l.lock();
        spinning--;
        if( !ready && live ) { asleep++; cv.wait(l, [&] { return ready || !live; }); asleep--; }
        continue;
      }
      Run& r = R[k];
      const int job = r.next++;
      ready--;
      last = k;
      l.unlock();
      r.T->HostJob(job);
      l.lock();
      if( --r.left==0 ) Advance(k, l);
    }
  }
};
static void HostTrainBatch(const std::vector<NetTrainer*>& Ts, Pool& pool, double t0, TrainShare* share = 0) {
  TrainQueue Q;
  Q.share = share;
  for( size_t k = 0; k<Ts.size(); k++ ) {
    NetTrainer* T = Ts[k];
    T->hr = NetTrainer::HostRun(); T->hr.t0 = t0;
    if( share ) T->hr.slot = &share->aide[share->at0[k]];
    Q.R.push_back({T});
  }
  Q.live = int(Ts.size());
  pool.Run(pool.n_threads, [&](int, int) { Q.Work(); });
}

// the batch's networks, trained together on the device, or by the
// host's threads
static void TrainBatch(std::vector<std::unique_ptr<SegJob>>& B) {
  std::vector<NetTrainer*> Ts;
  qword units = 0, per = 0;
  int ep = 0, first = -1, last = -1;
  for( auto& j : B ) if( j->T ) {
    NetTrainer& T = *j->T;
    Ts.push_back(&T);
    units += qword(T.o.epochs)*T.nw*T.ns; per += qword(T.nw)*T.ns; ep = std::max(ep, T.o.epochs);
    if( first<0 ) first = j->si;
    last = j->si;
  }
  if( Ts.empty() ) return;
  NewSegment(B[0]->si);                          // a failure: the next process starts from it
  g_prog.Segment(first, B[0]->ns, last);
  g_prog.Step("training", units, false, per, ep);
  const double t0 = wall();
  for( NetTrainer* T : Ts ) T->gave_up = false;
  if( g_team ) {
    g_team->Train(Ts, t0, [&](const std::vector<NetTrainer*>& v, TrainShare* s) { HostTrainBatch(v, v[0]->pool, t0, s); });
    g_st.train_s += wall()-t0;
    return;
  }
  const bool dev = NetClTrainBatch(Ts);
  if( !dev ) {
    g_prog.Restart();
    HostTrainBatch(Ts, Ts[0]->pool, t0);
  }
  for( NetTrainer* T : Ts ) T->on_device = dev;
  g_st.train_s += wall()-t0;
}

// a segment after its batch's training: the network kept or not, the code,
// its check, its place in the archive
static void FinishSegment(SegJob& j, const Files& files, const Opt& O, Pool& pool, Wr& out, double t0) {
  j.Live();
  Settle(j, pool);
  g_prog.Segment(j.si, j.ns);
  const uint n = j.n;
  const byte* d = j.d.data();
  Tree tr;
  tr.Build(j.mask);
  Wr mw;                                       // the network, if it is kept
  if( j.T ) {
    NetTrainer& T = *j.T;
    const double t1 = wall();
    const double nest = T.Finish(t0);
    g_st.train_s += wall()-t1;
    g_st.windows += T.wins*T.ng;
    if( T.on_device ) g_st.dev_windows += T.wins*T.ng;
    const double est = j.est;
    const uint csize = j.cfg.csize;
    if( O.verbose && T.gave_up ) j.Say("  network: no gain over the bank, stopped after %.1fs\n", T.train_s);
    else if( O.verbose ) j.Say("  network trained in %.1fs%s: %.0f B model + %.0f B data (estimate)\n", T.train_s, T.by.empty() ? "" : (" by "+T.by+T.Shared()).c_str(), T.mbytes, T.dbytes);
    const double t2 = wall();
    size_t s1 = 0;
    if( O.net==1 || nest<est ) {
      NetInt I, net;
      T.Export(I);
      I.Write(mw);
      Rd rd(mw.b.data(), mw.b.data()+mw.b.size());
      if( !net.Read(rd, T.sh) ) die("internal: the model does not read back");
      s1 = CodeRecord(j.rec, d, n, csize, tr, &net, pool, j.lanes, "coding", &j.cfg)+mw.b.size();
      if( O.verbose ) j.Say("  coded: bank + network %zu B (%zu B model)\n", s1, mw.b.size());
    }
    // the bank alone codes to no less than its cost: it is only coded if
    // that could still win
    if( !s1 || (O.net!=1 && double(s1)>=est) ) {
      std::vector<std::vector<byte>> l2;
      const size_t s0 = CodeRecord(j.rec, d, n, csize, tr, 0, pool, l2, s1 ? "coding without the network" : "coding");
      if( O.verbose ) j.Say("  coded: bank %zu B\n", s0);
      if( !s1 || s0<=s1 ) { j.lanes.swap(l2); mw.b.clear(); }
    }
    g_st.code_s += wall()-t2;
    if( !mw.b.empty() ) { g_st.nnet++; g_st.model += mw.b.size(); }
    if( !T.gave_up && (!j.from || j.from_given) ) {
      NetStart s;
      T.Save(s);
      s.cls = j.cls;
      s.from = "the network of segment "+std::to_string(j.si+1);
      g_full = s;
      if( n>=START_MIN && g_start[j.cls].Empty() ) g_start[j.cls] = s;   // a given start stays: it did as well
    }
    j.T.reset();
    std::vector<word>().swap(j.rec);
  }
  Wr w;
  PutBank(w, j.cfg, j.mask, mw.b, j.lanes);
  std::vector<std::vector<byte>>().swap(j.lanes);
  int mode = MODE_RAW;
  if( w.b.size()<n ) { mode = MODE_BANK; j.d.swap(w.b); }    // d: the segment's code
  const std::vector<byte>& c = j.d;
  if( O.verify ) {
    const double t3 = wall();
    Rd r(c.data(), c.data()+c.size());
    const Stats keep = g_st;
    g_prog.Step("verifying", n, true);            // (by the host, which defines the format)
    const bool ok = DecodeSegment(r, mode|j.flags, n, pool)==Gather(*j.runs, files) && r.p==r.e;
    g_st = keep;
    if( !ok ) die("verification failed: the decoded segment differs");
    g_st.verify_s += wall()-t3;
    if( O.verbose ) j.Say("  verified by decoding (%.1fs)\n", wall()-t3);
  }
  if( O.verbose ) j.Say("  -> %s, %zu bytes\n", kModeName[mode], c.size());
  g_st.nseg[mode]++;
  g_st.bytes[mode] += n;
  out.var(j.runs->size());
  for( auto& p : *j.runs ) { out.var(p.file); out.var(p.off); out.var(files[p.file].size()-p.off-p.len); }
  out.u8(byte(mode|j.flags));
  out.put(c);
}

// the segments from s0 on: batches of segments prepared, their networks
// trained together, then each finished and written in order.  A segment
// joins a batch unless it is waiting for its start: its class has none yet,
// and a network of the batch may become it (one of 1 MiB or more, trained
// from scratch).  A device's batch also has slots, for networks that train
// as long as its first (from a start or not), with as many lanes a step.
// Any batch gives the archive that one segment at a time gives
static void EncodeSegments(const std::vector<std::vector<Piece>>& segs, size_t s0, const Files& files, const Opt& O, Pool& pool, Wr& out) {
  const int ns = int(segs.size());
  std::unique_ptr<SegJob> next;                  // prepared, for the next batch
  size_t s = s0;
  if( g_team && O.net ) g_team->Ahead(O.no, O.slots, ns-int(s0));
  while( s<segs.size() || next ) {
    std::vector<std::unique_ptr<SegJob>> B;
    std::vector<NetTrainer*> Ts;
    qword bytes = 0;
    int slots = 1;
    g_re.next = next ? next->si : int(s);
    for( ;; ) {
      if( !next ) {
        if( s>=segs.size() ) break;
        next.reset(new SegJob);
        PrepSegment(*next, segs[s], files, O, pool, int(s), ns, B.empty());
        s++;
      }
      SegJob& j = *next;
      if( B.empty() ) j.Live();
      if( !B.empty() && bytes+j.n>(qword(128)<<20) ) break;
      if( j.T ) {
        if( Ts.empty() ) {
          // the host: the more networks, the longer all its threads have work
          slots = NetClOn() ? std::max(1, NetClSlots(O.no.h, j.T->nb*16, O.slots)) : O.slots ? O.slots : ns;
          // auto: the segments left in even batches on a device (24 in 20 slots:
          // 12 and 12)
          const int left = ns-j.si, nbat = (left+slots-1)/slots;
          if( !O.slots && NetClOn() ) slots = std::max(1, (left+nbat-1)/nbat);
        }
        const NetStart* f = StartOf(j, O);
        bool fits = int(Ts.size())<slots;
        if( fits && !Ts.empty() ) {
          const NetTrainer& a = *Ts[0];
          fits = !NetClOn() || (a.nb==j.T->nb && a.o.epochs==(f ? O.ft : O.no.epochs));
          for( auto& k : B ) if( O.ft && !f && k->T && k->cls==j.cls && !k->from && k->n>=START_MIN ) fits = false;
          if( fits ) { Ts.push_back(j.T.get()); fits = NetClFits(Ts); Ts.pop_back(); }
        }
        if( !fits && !Ts.empty() ) break;
        Admit(j, O);
        Ts.push_back(j.T.get());
      }
      bytes += j.n;
      B.push_back(std::move(next));
      if( Ts.empty() ) break;                    // the bank alone: nothing to wait for
    }
    const double t0 = wall();
    TrainBatch(B);
    for( auto& j : B ) { FinishSegment(*j, files, O, pool, out, t0); j.reset(); }
  }
}

static std::vector<byte> ReadFile(const char* path) {
  FILE* f = fopen(path, "rb");
  if( !f ) die("cannot open %s", path);
  std::vector<byte> d;
  byte buf[1<<16];
  size_t k;
  while( (k = fread(buf, 1, sizeof(buf), f))>0 ) d.insert(d.end(), buf, buf+k);
  if( ferror(f) ) die("cannot read %s", path);           // a directory, among others
  fclose(f);
  return d;
}
static void WriteFile(const char* path, const byte* d, size_t n) {
  FILE* f = fopen(path, "wb");
  if( !f ) die("cannot create %s", path);
  const bool ok = !n || fwrite(d, 1, n, f)==n;
  if( fclose(f)!=0 || !ok ) die("cannot write %s", path);
}
// the directory x extracts to, if it is not there yet
static const char* BaseName(const char* p) {
  const char* b = p;
  for( const char* q = p; *q; q++ ) if( *q=='/' || *q=='\\' ) b = q+1;
  return b;
}

// the same for all names of one file: here a and A may be one
static std::string FileKey(std::string s) {
#if defined(_WIN32) || defined(__APPLE__)
  for( char& c : s ) if( c>='A' && c<='Z' ) c += 32;
#endif
  return s;
}

static const char kMagic[] = "GST5";

static void Compress(const std::vector<std::string>& in, const char* outp, const Opt& O, Pool& pool) {
  // an archive holds names without their directories
  std::vector<std::string> names;
  for( auto& p : in ) names.push_back(BaseName(p.c_str()));
  std::set<std::string> taken;
  for( auto& s : names ) if( !taken.insert(FileKey(s)).second ) die("two of the files are named %s: x would write one over the other", s.c_str());
  for( const char* const* t : kStarts ) {           // a file's start (-w) replaces its class's
    NetStart s;
    if( !O.ft || !O.builtin ) break;
    if( !Builtin(t, s) || s.cls<0 || s.cls>2 ) die("a built-in start is damaged");
    if( s.h!=O.no.h || s.e!=O.no.e ) continue;
    s.given = true;
    s.from = std::string("the built-in ")+(s.cls==0 ? "text" : s.cls==1 ? "x86" : "other")+" start";
    const int c = s.cls;
    g_start[c] = std::move(s);
  }
  if( !O.start_in.empty() ) {
    NetStart s;
    if( !s.FromBytes(ReadFile(O.start_in.c_str())) || s.cls<0 ) die("%s: not a network written by -N", O.start_in.c_str());
    if( s.h!=O.no.h || s.e!=O.no.e ) die("%s: a network of h%d e%d, not of -H's h%d e%d", O.start_in.c_str(), s.h, s.e, O.no.h, O.no.e);
    s.given = true;
    s.from = "the network in "+O.start_in;
    const int c = s.cls;
    g_start[c] = std::move(s);
  }
  Files files;
  for( auto& p : in ) {
    files.push_back(ReadFile(p.c_str()));
    if( files.back().size()>0xFFFFFFFFu ) die("%s: files of 4 GiB and more are not supported", p.c_str());
  }
  std::vector<Piece> pieces;
  for( uint f = 0; f<files.size(); f++ ) {
    const uint n = uint(files[f].size());
    if( !n ) continue;
    if( O.segment ) for( auto& r : SegmentFile(files[f].data(), n, O.s, &pool) ) pieces.push_back({f, r.first, r.second-r.first});
    else pieces.push_back({f, 0, n});
  }
  std::vector<std::vector<Piece>> segs;
  if( O.segment ) segs = Cluster(pieces, files, O.s);
  else for( auto& p : pieces ) segs.push_back({p});
  if( O.verbose ) say("%zu file(s), %zu piece(s), %zu segment(s)\n", files.size(), pieces.size(), segs.size());
  // the options that set the size and the speed, to compare runs of different builds
  std::string on;
  if( g_team ) on = g_team->List();
  else on = std::to_string(g_ocl ? g_ocl->index : -1);
  if( O.verbose ) say("options: -d %s -l %u -C %u -S %u -b %d -m %d -e %d -E %d -w %s -H %d,%d,%d\n", on.c_str(), O.lanes, O.maxctx, O.s.cap, O.epoch, O.search,
                      O.no.epochs, O.ft, !O.start_in.empty() ? O.start_in.c_str() : O.builtin ? "(built-in)" : "none", O.no.h, O.no.e, O.no.T);
  Wr out;
  out.put(kMagic, 4);
  out.var(files.size());
  for( uint f = 0; f<files.size(); f++ ) {
    const std::string b = in.size()>1 ? names[f] : "";
    out.var(b.size());
    out.put(b.data(), b.size());
    out.var(files[f].size());
    out.u32(Checksum(files[f].data(), files[f].size()));
  }
  out.var(segs.size());
  size_t s0 = 0;
  // a new process after a device's failure (relaunch.inc) goes on after the
  // segments that are done: their code and the statistics, in a file
  if( !g_re.path.empty() ) {
    const std::vector<byte> z = ReadFile(g_re.path.c_str());
    remove(g_re.path.c_str());
    uint at[2];
    qword sl = 0;                                // the starts' bytes
    size_t h = sizeof(at)+sizeof(g_st)+sizeof(sl);
    if( z.size()<h ) die("%s: not of these files", g_re.path.c_str());
    memcpy(at, &z[0], sizeof(at));
    memcpy((void*)&g_st, &z[sizeof(at)], sizeof(g_st));
    memcpy(&sl, &z[sizeof(at)+sizeof(g_st)], sizeof(sl));
    if( sl>z.size()-h ) die("%s: not of these files", g_re.path.c_str());
    Rd sr(&z[h], &z[h]+sl);
    GetStarts(sr);
    h += size_t(sl);
    if( z.size()<h+out.b.size() || memcmp(&z[h], out.b.data(), out.b.size()) ) die("%s: not of these files", g_re.path.c_str());
    if( at[0]>=segs.size() || at[1]!=segs.size() ) die("%s: not of these files", g_re.path.c_str());
    out.b.assign(z.begin()+h, z.end());
    s0 = at[0];
  }
  g_re.path = std::string(outp)+".resume";
  g_re.most = 16;
  g_re.save = [&](FILE* f) {
    const uint at[2] = {uint(g_re.next), uint(segs.size())};
    Wr sw;
    PutStarts(sw);
    const qword sl = sw.b.size();
    return fwrite(at, 1, sizeof(at), f)==sizeof(at) && fwrite(&g_st, 1, sizeof(g_st), f)==sizeof(g_st) &&
           fwrite(&sl, 1, sizeof(sl), f)==sizeof(sl) && fwrite(sw.b.data(), 1, sw.b.size(), f)==sw.b.size() &&
           fwrite(out.b.data(), 1, out.b.size(), f)==out.b.size();
  };
  EncodeSegments(segs, s0, files, O, pool, out);
  g_re = Resume();                               // (what it holds ends here)
  WriteFile(outp, out.b.data(), out.b.size());
  if( !O.start_out.empty() ) {
    if( g_full.Empty() ) say("gstt2: -N: no network was trained in full, %s not written\n", O.start_out.c_str());
    else { const std::vector<byte> b = g_full.Bytes(); WriteFile(O.start_out.c_str(), b.data(), b.size()); }
  }
  g_prog.Stop();
  size_t tot = 0;
  for( auto& f : files ) tot += f.size();
  if( !O.quiet ) fprintf(stderr, "%zu -> %zu bytes (%.4f bpc)", tot, out.b.size(), tot ? out.b.size()*8.0/tot : 0.0);
}

// the files' checksums and their writing while the segments decode: a thread
// takes each file as far as its runs are done from its start, and appends that
// to the file (FNV-1a goes byte by byte, 0.08 s for 100 MB, and writing 100 MB
// took 0.23 s on Windows; the host waits for the device meanwhile).  A file is
// open only while a part of it is written.  Discard: remove what was written
// so far
struct Sums {
  const Files& files;                            // each is there from its first run on
  const std::vector<size_t>& size;
  const std::vector<std::string>& paths;
  std::vector<uint> h;
  std::vector<size_t> at;                        // taken up to here
  std::vector<std::vector<std::pair<size_t, size_t>>> got;   // runs done beyond it
  std::vector<char> made;                        // the file was created
  std::string err;                               // the thread's first failure
  std::thread th;
  Sums(const Files& f, const std::vector<size_t>& z, const std::vector<std::string>& p) : files(f), size(z), paths(p), h(f.size(), 2166136261u), at(f.size(), 0), got(f.size()), made(f.size(), 0) {}
  ~Sums() { if( th.joinable() ) th.join(); }
  void Done(uint f, size_t off, size_t len) { got[f].push_back({off, off+len}); }
  void Discard() {
    if( th.joinable() ) th.join();
    for( size_t f = 0; f<files.size(); f++ ) {
      if( made[f] ) remove(paths[f].c_str());
      if( at[f] ) got[f].push_back({0, at[f]});             // (what comes later starts over)
      h[f] = 2166136261u; at[f] = 0; made[f] = 0;
    }
  }
  // appends d[a, b) to file f, created at its start
  void Put(size_t f, size_t a, size_t b) {
    if( !err.empty() ) return;
    FILE* o = fopen(paths[f].c_str(), a ? "ab" : "wb");
    if( !o ) { err = "cannot create "+paths[f]; return; }
    made[f] = 1;
    const bool w = b==a || fwrite(files[f].data()+a, 1, b-a, o)==b-a;
    if( fclose(o)!=0 || !w ) err = "cannot write "+paths[f];
  }
  // the next part, in the thread; all: the rest, now
  void Go(bool all) {
    if( th.joinable() ) th.join();
    if( !err.empty() ) die("%s", err.c_str());
    std::vector<std::pair<size_t, size_t>> part(files.size());
    for( size_t f = 0; f<files.size(); f++ ) {
      auto& g = got[f];
      std::sort(g.begin(), g.end());
      size_t e = at[f], k = 0;
      for( ; k<g.size() && g[k].first<=e; k++ ) e = std::max(e, g[k].second);
      g.erase(g.begin(), g.begin()+k);
      part[f] = {at[f], all ? size[f] : e};
      at[f] = part[f].second;
    }
    auto run = [this, part] {
      for( size_t f = 0; f<part.size(); f++ ) {
        const size_t a = part[f].first, b = part[f].second;
        if( b==a && (made[f] || b<size[f]) ) continue;          // (an empty file is made once)
        h[f] = ChecksumAdd(h[f], files[f].data()+a, b-a);
        Put(f, a, b);
      }
    };
    if( all ) { run(); if( !err.empty() ) die("%s", err.c_str()); }
    else th = std::thread(run);
  }
};

// whether the runs cover every file, each byte once
static bool Tiled(std::vector<Piece>& runs, const std::vector<size_t>& size) {
  std::vector<size_t> at(size.size(), 0);
  std::sort(runs.begin(), runs.end(), [](const Piece& a, const Piece& b) { return a.off<b.off; });
  for( auto& p : runs ) if( p.len ) { if( p.off!=at[p.file] ) return false; at[p.file] += p.len; }
  return at==size;
}

// what each backend did, for -v
struct Did { std::string name; bool dev; int segs, lost; size_t bytes; double busy, core; bool on; };
static std::vector<Did> g_did;

// what the backends' threads read: it stays when they are left at work
struct DecWork {
  std::vector<byte> a;                           // the archive
  std::deque<DecJob> segs;
  std::recursive_mutex omx;
  std::vector<std::unique_ptr<Backend>> own;
  std::unique_ptr<Schedule> S;
};

// devs: the devices, by number; host: it decodes beside them, not only what
// they cannot
static void Decompress(const char* inp, const char* outp, int multi, const Opt& O, const std::vector<int>& devs, bool host, Pool& pool) {
  const double ts = wall();
  std::unique_ptr<DecWork> work(new DecWork);
  std::vector<byte>& a = work->a;
  a = ReadFile(inp);
  const size_t asize = a.size();
  Rd r(a.data(), a.data()+asize);
  const byte* mg = r.take(4);
  if( !memcmp(mg, "GST2", 4) || !memcmp(mg, "GST3", 4) || !memcmp(mg, "GST4", 4) ) die("%s was made by an older gstt2, with another %s", inp, mg[3]=='3' ? "arithmetic coder" : "bank");
  if( memcmp(mg, kMagic, 4) ) die("%s is not a gstt2 archive", inp);
  const size_t nf = size_t(r.var());
  if( nf>(1u<<20) ) die("corrupt archive");
  std::vector<std::string> names(nf);
  Files files(nf);
  std::vector<size_t> size(nf);                  // (memory for a file when it gets its first bytes)
  std::vector<uint> sums(nf);
  for( size_t f = 0; f<nf; f++ ) {
    const size_t l = size_t(r.var());
    const byte* p = r.take(l);
    names[f].assign((const char*)p, l);
    const qword sz = r.var();
    if( sz>0xFFFFFFFFu ) die("corrupt archive");
    size[f] = size_t(sz);
    sums[f] = r.u32();
  }
  if( !multi && nf!=1 ) die("%s holds %zu files: use x", inp, nf);
  // where they go: written while the segments decode, removed if that fails
  std::vector<std::string> paths(nf);
  std::set<std::string> taken;
  if( multi ) MakeDir(outp);
  for( size_t f = 0; f<nf; f++ ) {
    if( !multi ) { paths[f] = outp; continue; }
    std::string nm = BaseName(names[f].c_str());
    if( nm.empty() || nm=="." || nm==".." || nm.find(':')!=std::string::npos ) nm = "file"+std::to_string(f);
    const std::string was = nm;
    while( !taken.insert(FileKey(nm)).second ) nm += "-"+std::to_string(f);
    if( nm!=was ) say("gstt2: file %zu is another %s: it becomes %s\n", f, was.c_str(), nm.c_str());
    paths[f] = std::string(outp)+"/"+nm;
  }
  // the output is one thread's: this one's, or one's that ends the process
  Sums* cur = 0;
  std::recursive_mutex& omx = work->omx;
  g_on_die = [&cur, &omx] { omx.lock(); if( cur ) cur->Discard(); };
  g_re.most = 2;                                 // (a new process starts over)
  g_re.undo = [&cur] { if( cur ) cur->Discard(); };         // (the lock is its caller's)
  // the segments' headers, before anything is decoded
  const qword ns = r.var();
  std::deque<DecJob>& segs = work->segs;
  std::vector<Piece> all;
  for( qword s = 0; s<ns; s++ ) {
    segs.emplace_back();
    DecJob& j = segs.back();
    j.si = int(s);
    const qword nr = r.var();
    if( nr>size_t(r.e-r.p)/3 ) die("corrupt segment table");
    j.runs.resize(nr);
    qword n = 0;
    for( auto& p : j.runs ) {
      const qword fi = r.var(), off = r.var(), rest = r.var();
      if( fi>=nf || off>size[fi] || rest>size[fi]-off ) die("corrupt segment table");
      p.file = uint(fi); p.off = off; p.len = uint(size[fi]-off-rest);
      n += p.len;
    }
    if( n>0xFFFFFFFFu ) die("corrupt segment table");
    j.n = uint(n);
    j.mode = int(r.u8());
    if( j.mode&~(15|MODE_X86) || (j.mode&15)>MODE_BANK ) die("unknown segment mode %d", j.mode);
    ParseSegment(r, j);
    if( j.si==g_re.seg ) j.fails = g_re.fails[DEV_BANK];
    all.insert(all.end(), j.runs.begin(), j.runs.end());
    g_st.nseg[j.mode&15]++;
    g_st.bytes[j.mode&15] += n;
  }
  if( !Tiled(all, size) ) die("corrupt segment table: the segments do not cover each file once");
  if( r.p!=r.e ) die("corrupt archive: %zu bytes after the last segment", size_t(r.e-r.p));
  std::vector<DecJob*> jobs;
  for( DecJob& j : segs ) if( !Trivial(j) ) jobs.push_back(&j);
  const int nd = int(devs.size());
  pool.Init(O.threads);
  if( nd && O.verbose ) say("threads: %d for the host's decoding%s beside %d device%s, of %d\n", HostThreads(O.threads, nd, jobs.size()), host ? "" : " (of what the devices cannot)", nd, nd>1 ? "s" : "", O.threads);
  pool.Run(int(jobs.size()), [&](int k, int) { ParseNet(*jobs[k]); });
  g_st.parse_s = wall()-ts;
  qword tot = 0;
  for( size_t z : size ) tot += z;
  g_prog.Step(multi ? "extracting" : "decoding", tot, true);
  for( ;; ) {
    Sums sum(files, size, paths);
    { std::lock_guard<std::recursive_mutex> g(omx); cur = &sum; }
    // a decoded segment's bytes into the files
    auto put = [&](DecJob& j) {
      std::lock_guard<std::recursive_mutex> g(omx);
      if( j.mode&MODE_X86 ) X86Transform(j.d.data(), j.n, -1);
      qword o = 0;
      for( auto& p : j.runs ) if( p.len ) {
        files[p.file].resize(size[p.file]);
        std::copy_n(j.d.begin()+o, p.len, files[p.file].begin()+p.off);
        o += p.len;
        sum.Done(p.file, p.off, p.len);
      }
      std::vector<byte>().swap(j.d);
      sum.Go(false);
    };
    std::vector<std::unique_ptr<Backend>>& own = work->own;
    std::vector<Backend*> be;
    g_used.clear();
    work->S.reset();
    own.clear();
#if GSTT_OPENCL
    if( !g_nodev ) for( int n : devs ) own.emplace_back(new DevBackend(n, int(own.size()), O.verbose));
#endif
    own.emplace_back(new HostBackend(pool, O.threads));
    own.back()->spare = !host && own.size()>1;
    for( auto& b : own ) be.push_back(b.get());
    work->S.reset(new Schedule(be, jobs, omx));
    Schedule& S = *work->S;
    S.Start();
    for( DecJob& j : segs ) if( Trivial(j) ) { DoTrivial(j); put(j); }
    for( size_t k = 0; k<jobs.size(); k++ ) put(*S.Next());
    { std::lock_guard<std::recursive_mutex> g(omx); sum.Go(true); }
    size_t bad = 0;
    while( bad<nf && sum.h[bad]==sums[bad] ) bad++;
    const bool through = S.Stop(bad<nf);         // (the end: not of a device that still opens, or runs what is done)
    std::lock_guard<std::mutex> sl(S.mx);
    int worked = 0;
    double one = 0;
    g_st.decoded = g_st.dev_decoded = 0;
    g_did.clear();
    for( auto& b : own ) {
      g_st.decoded += b->bytes;
      if( b->dev ) g_st.dev_decoded += b->bytes;
      if( b->segs ) { worked++; one = b->core; }
      const bool on = b->job || b->state==Backend::OPENS;
      if( b->segs || b->lost || on ) g_did.push_back({b->name, b->dev, b->segs, b->lost, b->bytes, b->busy, b->core, on});
#if GSTT_OPENCL
      if( b->dev && !on && b->state!=Backend::AWAY ) g_used.push_back(&static_cast<DevBackend&>(*b).D);
#endif
    }
    g_st.decode_s = worked==1 ? one : S.last-S.first;
    if( bad==nf || (g_st.dev_decoded && getenv("GSTT2_CL_TIMING")) ) {
      // (a timing run of kernels that decode wrongly (GSTT2_CL_OPT=-DXA ...):
      // no second decoding by the host)
      if( bad<nf ) say("gstt2: checksum mismatch in file %zu (GSTT2_CL_TIMING: kept)\n", bad);
      if( !through || !g_used.empty() ) { g_working = true; work.release(); }     // (Leave ends the process; Report reads the devices)
      break;
    }
    if( !g_st.dev_decoded ) die("checksum mismatch in file %zu", bad);
    {
      std::lock_guard<std::recursive_mutex> g(omx);
      sum.Discard();                             // (the next try writes the files again)
      cur = 0;
    }
    DropDev("a device decoded to a wrong checksum");      // the archive's fault, or the device's?
    for( DecJob* j : jobs ) j->Again();
    g_prog.Restart();
  }
  g_st.all_s = wall()-ts;
  g_on_die = nullptr;
  g_re.undo = nullptr;
  g_prog.Stop();
  if( !O.quiet ) fprintf(stderr, "%zu -> %zu bytes", asize, size_t(tot));
  const double mbs = g_st.decoded/1e6/std::max(1e-9, g_st.decode_s);
  int by = 0;
  for( auto& d : g_did ) by += d.dev && d.segs;
  const std::string on = by>1 ? std::to_string(by)+" devices" : "the device";
  if( !O.quiet && g_st.decoded ) fprintf(stderr, " (%.*f MB/s on %s)", mbs<0.1 ? 3 : 1, mbs,
                                       g_st.dev_decoded==g_st.decoded ? on.c_str() : g_st.dev_decoded ? (on+" and the host").c_str() : "the host");
}

static void Usage() {
  fprintf(stderr,
    "usage: gstt2 c|d [options] input output    compress, decompress a file\n"
    "       gstt2 a [options] archive files...  compress several files\n"
    "       gstt2 x [options] archive directory extract them\n"
    "       gstt2 l [-v] [-K dir]               list the OpenCL devices (-v: build\n"
    "                                           the kernels, time the memory)\n"
    "options:\n"
    "  -d N        run the bank and train the network on OpenCL device N (gstt2 l\n"
    "              lists them).  Without it, with -d -1 (any N below 0) or an N\n"
    "              not listed, and where the device fails, the host does.  The\n"
    "              archives are the same format: either decodes them\n"
    "  -d N,M,...  on several at once, -1 being the host: -d -1,0 on the host and\n"
    "              device 0.  As fast as the best of them, or faster: a slow one\n"
    "              loses its part.  (Compression: who trains a network depends on\n"
    "              the clock, and so may a few bytes of the archive)\n"
    "  -v          statistics    -q  quiet    -k  verify each segment by decoding it\n"
    "  -t N        threads (all cores).  Decoding on devices takes one of them for\n"
    "              each, and one for the output if the host is left with 8 or more\n"
    "              and the archive has several segments\n"
    "  -K dir      keep the OpenCL programs built in dir and load them from there\n"
    "              (NVIDIA: their PTX, with the build log in a .txt)\n"
    "compression options:\n"
    "  -a A        bank: no network; net: always keep the network; auto: keep the\n"
    "              smaller (default).  Segments under 64 KB never get one\n"
    "  -e N        training epochs from scratch (80)\n"
    "  -E N        epochs of a fine-tune from a start (40; 0: every network from\n"
    "              scratch).  A segment's start is the built-in start of its class\n"
    "              (text, x86 code) or one from -w; in a class without one, the\n"
    "              network of the first segment of the class of 1 MB or more\n"
    "  -w file     a start from a file (-N) in place of the built-in one of its\n"
    "              class; -w none: no built-in starts\n"
    "  -N file     write the last network trained in full (not from a start of the\n"
    "              archive) to a file, as a start for -w\n"
    "  -j N        segments trained at once on the device (auto: a GPU up to 32,\n"
    "              16 work-groups of 4 lanes for each compute unit; a CPU's 16\n"
    "              lanes for each), or\n"
    "              on the host (auto: one a thread; a team of threads each when\n"
    "              fewer).  The archive is the same for any N\n"
    "  -g N        lanes of a training step (64)\n"
    "  -H h,e[,T]  network state and embedding size (multiples of 16), BPTT\n"
    "              window (64,32,32)\n"
    "  -B X        learning rate (0.012)     -W X  weight average decay (0.998; 0 off)\n"
    "  -L X        weight of the model size in the loss (1)\n"
    "  -m N        rounds of the context search (1; 0: candidate sets only)\n"
    "  -c N        bytes per lane (auto: as -l says; half as many lanes while that\n"
    "              gains 3%%)\n"
    "  -C N        contexts a segment at most (6 to 22; 8): more compress better and\n"
    "              are slower.  0: 22, the search's own limit\n"
    "  -l N        auto lanes: up to N, of 2 KB or more (1312: 16 on each of an RTX\n"
    "              3090's 82 SMs, so a segment of 2.7 MB or more runs all of them\n"
    "              at once).  0: 256, more of 4 KB in segments over 1 MB\n"
    "  -b N        bytes a lane codes between updates of the models, a power of two\n"
    "              up to 16 (8): more is faster on a device and compresses less\n"
    "  -G t[,n]    the bank's first layer learns from 1 in 2^n of the bits it\n"
    "              predicted with an error under 2^(t-9) (5,2), with 2^n times the\n"
    "              step: fewer updates, faster on a device.  0: from all\n"
    "  -x N        x86 branch transform: 2 when the segment looks like x86 code\n"
    "              (default), 1 always, 0 off\n"
    "  -s N        seed          -n  no segmentation of the input\n"
    "  -M N        model size for segmentation, bytes (12000)\n"
    "  -S N        largest segment (4194304)\n");
  exit(1);
}

static void Report(char cmd, double secs) {
  fprintf(stderr, "stats:\n  segments:");
  for( int m = 0; m<2; m++ ) if( g_st.nseg[m] ) fprintf(stderr, " %d %s (%zu B)", g_st.nseg[m], kModeName[m], g_st.bytes[m]);
  fprintf(stderr, "\n");
  if( cmd=='c' || cmd=='a' ) {
    fprintf(stderr, "  %d segment(s) with a network, %zu B of models\n", g_st.nnet, g_st.model);
    fprintf(stderr, "  context search %.1fs, bank pass %.1fs, training %.1fs (%ld windows, %ld on the device), coding %.1fs",
            g_st.search_s, g_st.bank_s, g_st.train_s, g_st.windows, g_st.dev_windows, g_st.code_s);
    if( g_st.verify_s ) fprintf(stderr, ", verification %.1fs", g_st.verify_s);
    fprintf(stderr, "\n");
    if( g_team ) { g_team->Report(stderr); g_team->End(); }
    else if( g_srch_dev ) fprintf(stderr, "  the search's candidates: %ld on the device's mixers, %ld one by one\n", long(g_srch_dev), long(g_srch_one));
  } else {
    fprintf(stderr, "  decoding %.4fs, %zu B of %zu on devices\n", g_st.decode_s, g_st.dev_decoded, g_st.decoded);
    for( auto& d : g_did ) {
      fprintf(stderr, "  %s: %d segment%s, %zu B in %.3fs (%.1f MB/s); %.3fs besides (transfers, the kernels' builds)", d.name.c_str(), d.segs, d.segs==1 ? "" : "s", d.bytes, d.core, d.bytes/1e6/std::max(1e-9, d.core), std::max(0.0, d.busy-d.core));
      if( d.lost ) fprintf(stderr, "; %d that another was the first to decode", d.lost);
      if( d.on ) fprintf(stderr, "; not waited for at the end");
      fprintf(stderr, "\n");
    }
    fprintf(stderr, "  the archive and its headers %.3fs, all %.3fs\n", g_st.parse_s, g_st.all_s);
  }
  fprintf(stderr, "  total %.2fs\n", secs);
  for( OclDev* d : g_used ) if( d->ok ) d->Report(stderr);
}

// gstt2 l -v: the kernels built on a device, and its memory's speed
static void ListKernels(OclDev* d, FILE* f) {
  BankCl::ListKernels(d, f); NetClListKernels(d, f); MemRates(d, f);
#if GSTT_OPENCL
  if( !d->cache.empty() ) fprintf(f, "        kernel cache %s: %d programs loaded from it, %d written to it\n", FullPath(d->cache).c_str(), d->cache_hits, d->cache_saved);
#endif
}

int main(int argc, char** argv) {
  const double tm = wall();
  ResumeInit(argv);
#if defined(__SSE3__)
  _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
  _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
  if( argc>=2 && !strcmp(argv[1], "l") ) {
    bool v = false;
    for( int i = 2; i<argc; i++ )
      if( !strcmp(argv[i], "-v") ) v = true;
      else if( !strncmp(argv[i], "-K", 2) ) { if( argv[i][2] ) g_cl_cache = argv[i]+2; else if( i+1<argc ) g_cl_cache = argv[++i]; else Usage(); }
      else Usage();
    OclList(stdout, v ? ListKernels : 0);
    return 0;
  }
  if( argc<3 || strlen(argv[1])!=1 ) Usage();
  std::set_new_handler([] { die("out of memory"); });
  const char cmd = argv[1][0];
  Opt O;
  std::vector<std::string> pos;
  for( int i = 2; i<argc; i++ ) {
    const char* a = argv[i];
    if( a[0]!='-' || !a[1] ) { pos.push_back(a); continue; }
    if( strchr("nvkq", a[1]) && a[2] ) Usage();              // no value to take
    auto val = [&]() -> const char* { if( a[2] ) return a+2; if( i+1>=argc ) Usage(); return argv[++i]; };
    switch( a[1] ) {
      case 'a': { const std::string s = val(); O.net = s=="bank" ? 0 : s=="net" ? 1 : s=="auto" ? 2 : -1; if( O.net<0 ) Usage(); break; }
      case 'e': O.no.epochs = atoi(val()); break;
      case 'E': O.ft = atoi(val()); break;
      case 'w': O.start_in = val(); if( O.start_in=="none" ) { O.start_in.clear(); O.builtin = false; } break;
      case 'N': O.start_out = val(); break;
      case 'j': O.slots = std::max(0, atoi(val())); break;
      case 'H': { int h = 0, e = 0, T = O.no.T; if( sscanf(val(), "%d,%d,%d", &h, &e, &T)<2 ) Usage(); O.no.h = h; O.no.e = e; O.no.T = T; break; }
      case 'B': O.no.lr = float(atof(val())); break;
      case 'W': O.no.ema = float(atof(val())); break;
      case 'L': O.no.lam = float(atof(val())); break;
      case 'm': O.search = atoi(val()); break;
      case 'c': O.csize = uint(std::max(0, atoi(val()))); break;
      case 'C': { const int k = atoi(val()); if( k && (k<6 || k>SEARCH_MAXC) ) die("-C: 6 to %d contexts, or 0", int(SEARCH_MAXC)); O.maxctx = uint(k); break; }
      case 'l': { const int k = atoi(val()); if( k<0 || k>BK_MAXLANES ) die("-l: 1 to %d lanes, or 0", int(BK_MAXLANES)); O.lanes = uint(k); break; }
      case 'b': O.epoch = atoi(val()); break;
      case 'G': { int a = 0, b = O.gn; if( sscanf(val(), "%d,%d", &a, &b)<1 ) Usage(); O.gt = a; O.gn = b; break; }
      case 'g': O.no.batch = atoi(val()); break;
      case 'x': O.x86 = atoi(val()); break;
      case 's': O.no.seed = strtoull(val(), 0, 10); break;
      case 'n': O.segment = 0; break;
      case 'M': O.s.M = atof(val()); break;
      case 'S': O.s.cap = uint(std::min(4294967295.0, std::max(1.0, atof(val())))); break;
      case 't': O.threads = atoi(val()); break;
      case 'd': {
        O.devices.clear();
        for( const char* p = val(); ; p++ ) {
          char* e;
          const long k = strtol(p, &e, 10);
          if( e==p || (*e && *e!=',') || k>1000000 ) Usage();
          const int d = k<0 ? -1 : int(k);
          if( std::find(O.devices.begin(), O.devices.end(), d)==O.devices.end() ) O.devices.push_back(d);
          if( !*(p = e) ) break;
        }
        if( O.devices.size()>Progress::SLOTS ) die("-d: at most %d devices", int(Progress::SLOTS));
        break;
      }
      case 'v': O.verbose++; break;
      case 'k': O.verify = 1; break;
      case 'K': g_cl_cache = val(); break;
      case 'q': O.quiet = 1; break;
      default: Usage();
    }
  }
  if( O.no.h<16 || O.no.h>NET_MAXH || O.no.h%16 || O.no.e<16 || O.no.e>NET_MAXE || O.no.e%16 || O.no.T<1 || O.no.T>256 )
    die("-H: h and e must be multiples of 16 (h <= %d, e <= %d), T 1..256", NET_MAXH, NET_MAXE);
  if( O.no.epochs<1 ) die("-e: at least 1 epoch");
  if( O.ft<0 ) die("-E: 0 or more epochs");
  if( O.epoch<1 || O.epoch>BK_MAXB || (O.epoch&(O.epoch-1)) ) die("-b: 1, 2, 4, 8 or 16");
  if( O.gt<0 || O.gt>9 || O.gn<0 || O.gn>3 || (O.gt && (128<<O.gt<<O.gn)>65536) ) die("-G: t 0..9, n 0..3, t+n <= 9");
  if( !(O.no.ema>=0 && O.no.ema<1) ) die("-W: a decay from 0 to below 1");
  if( !(O.s.M>=1) ) die("-M: at least 1 byte");
  if( O.threads<=0 ) O.threads = int(std::thread::hardware_concurrency());
  if( O.threads<=0 ) O.threads = 1;
  if( O.quiet ) O.verbose = 0;
  // (tells an old executable from a new one in a log)
  if( O.verbose ) fprintf(stderr, "gstt2 built " __DATE__ " " __TIME__ "\n");
  // The devices.  Where a list has a CPU's, or -1, the host takes part in all
  // that such a device leaves to it: the bank (a CPU's device only trains).
  // If -1 is there, a device's kind is only asked in its own thread: the host
  // is at work by then
  const bool dec = cmd=='d' || cmd=='x', enc = cmd=='c' || cmd=='a';
  std::vector<int> devs;
  const bool named = std::count(O.devices.begin(), O.devices.end(), -1)>0;
  bool host = named || O.devices.empty();
  for( int n : O.devices ) if( n>=0 && (dec || enc) ) {
    if( !named && (dec || O.devices.size()>1) && BankCl::Runs(n)==0 ) {
      host = true;
      if( dec ) { if( O.verbose ) fprintf(stderr, "opencl device %d: a CPU, the host's own code decodes instead\n", n); continue; }
    }
    devs.push_back(n);
  }
  OclDev one;                                    // the only device of a compression
  Pool pool;
  if( enc ) {
    pool.Init(O.threads);
    if( O.devices.size()==1 && devs.size()==1 ) {
      // (after a failure, in a new process: it may still need a while)
      for( int k = 0; k<3 && g_re.total && !one.Open(devs[0], O.verbose); k++ ) { one.Close(); std::this_thread::sleep_for(std::chrono::seconds(1<<k)); }
      if( one.ok || one.Open(devs[0], O.verbose) ) {
        if( O.verbose ) fprintf(stderr, "opencl device %d: %s\n", devs[0], one.name.c_str());
        g_ocl = &one;
        g_used.push_back(&one);
      } else fprintf(stderr, "gstt2: running on the host\n");
    } else if( !devs.empty() ) g_team = new Team(devs, host, named, O.verbose, pool.n_threads);
  }
  if( devs.empty() && O.verbose && (dec || enc) ) fprintf(stderr, "gstt2: running on the host%s\n", O.devices.empty() || O.devices[0]<0 ? " (no -d, or -d below 0)" : "");
  // the progress line, on a terminal
  g_line_stop = [] { g_prog.Stop(); };
  const double before = g_re.secs;               // what an earlier process took (relaunch.inc)
  g_prog.Start(!O.quiet && ErrIsTerminal(), before);
  g_nodev = g_re.nodev!=0;
  const double t0 = wall();
  if( cmd=='c' ) { if( pos.size()!=2 ) Usage(); Compress({pos[0]}, pos[1].c_str(), O, pool); }
  else if( cmd=='a' ) { if( pos.size()<2 ) Usage(); Compress(std::vector<std::string>(pos.begin()+1, pos.end()), pos[0].c_str(), O, pool); }
  else if( cmd=='d' ) { if( pos.size()!=2 ) Usage(); Decompress(pos[0].c_str(), pos[1].c_str(), 0, O, devs, host, pool); }
  else if( cmd=='x' ) { if( pos.size()!=2 ) Usage(); Decompress(pos[0].c_str(), pos[1].c_str(), 1, O, devs, host, pool); }
  else Usage();
  g_prog.Stop();
  const double secs = before+wall()-t0;
  if( !O.quiet ) fprintf(stderr, ", %.2fs\n", secs);
  if( O.verbose ) Report(cmd, secs);
  const double tc = wall();
  g_bankcl.reset();                              // before the device it runs on
  g_ocl = 0;
  const bool cl = one.ctx!=0;
  one.Close();
  if( O.verbose ) {
    if( cl ) fprintf(stderr, "  closed in %.2f s; ", wall()-tc);
    else fprintf(stderr, "  ");
    fprintf(stderr, "%.2f s from main's start (the rest of the wall time: the process's start and exit)\n", wall()-tm);
  }
  // the threads of several devices, or of one that decoded, end with the
  // process: a driver's own end takes as long as its start
  if( g_working ) Leave(0);
  return 0;
}
