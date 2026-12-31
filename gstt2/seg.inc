// seg.inc - which bytes share a model.
//
// Large files are cut top-down where the byte statistics change and the cuts
// are pruned bottom-up; small pieces (whole small files included) are then
// merged agglomeratively.  Both use the size of a segment as
//     C(segment) = M + order-0 entropy(data)
// with M the estimated coded size of a model, so that a split must save more
// than the model it adds and a merge must cost less than the model it saves.

struct Piece { uint file; qword off; uint len; };

// order-0 code length of a histogram, in bits (empirical entropy)
static double O0Bits(const uint* c, qword n) {
  if( !n ) return 0;
  double s = double(n)*log2((double)n);
  for( int i = 0; i<256; i++ ) if( c[i] ) s -= c[i]*log2((double)c[i]);
  return s;
}

struct SegOpt {
  double M = 12000;       // model size estimate, bytes
  uint step = 256;        // cut candidates every `step` bytes
  uint cap = 4u<<20;      // largest segment
};

// a histogram's counts with each count's c*log2(c) (O0Bits's terms, the
// same doubles) and its symbols in use in order: O0Bits of it in the same
// order, without a log for a count that did not change
struct Hist {
  uint c[256] = {};
  double f[256] = {};
  byte use[256];
  int nu = 0;
  qword n = 0;
  void Init(const uint* h) {
    n = 0; nu = 0;
    for( int i = 0; i<256; i++ ) {
      c[i] = h[i]; n += h[i];
      if( h[i] ) { f[i] = c[i]*log2((double)c[i]); use[nu++] = byte(i); }
    }
  }
  void Add(const byte* d, size_t k) {
    byte seen[256] = {}, chg[256];
    int nc = 0;
    for( size_t i = 0; i<k; i++ ) {
      const byte x = d[i];
      if( !c[x] ) { int j = nu++; for( ; j>0 && use[j-1]>x; j-- ) use[j] = use[j-1]; use[j] = x; }
      c[x]++;
      if( !seen[x] ) { seen[x] = 1; chg[nc++] = x; }
    }
    for( int j = 0; j<nc; j++ ) f[chg[j]] = c[chg[j]]*log2((double)c[chg[j]]);
    n += k;
  }
  double Bits() const {                          // = O0Bits(c, n)
    if( !n ) return 0;
    double s = double(n)*log2((double)n);
    for( int j = 0; j<nu; j++ ) s -= f[use[j]];
    return s;
  }
};

// Phase 1, maximal segmentation, no gain test (a cut that does not pay may
// enable deeper ones that do): each node cut where the order-0 sizes of its
// two sides add up to least.  A level of the tree at a time, its nodes'
// sides in pieces of SEG_PTS cut points (the histogram at each piece's
// start from one counting pass) on the pool's threads.  Phase 2: a cut kept
// only where the children beat the parent.  Both as one node at a time and
// one count at a time would give
enum { SEG_PTS = 2048 };
struct SegTree {
  struct Node { uint lo, hi; int l = -1, r = -1; uint h[256]; };
  std::vector<Node> t;
  const byte* d;
  SegOpt o;

  void Split(uint n, Pool* pool) {
    // the shortest side of a cut: a model's bytes, but no more than half of the
    // largest segment, which has to be cut whatever that costs (and 2*M fits)
    const uint M = uint(std::min(ceil(o.M), double(std::max(1u, o.cap/2))));
    t.assign(1, Node());
    t[0].lo = 0; t[0].hi = n;
    struct Cut { int id; uint first, np; std::vector<uint> at; std::vector<double> left, right; };
    std::vector<int> level{0};
    auto run = [&](int k, const std::function<void(int)>& f) {
      if( pool && k>1 ) pool->Run(k, [&](int j, int) { f(j); });
      else for( int j = 0; j<k; j++ ) f(j);
    };
    while( !level.empty() ) {
      std::vector<Cut> cs;
      std::vector<int> leaves;
      for( int id : level ) {
        const uint lo = t[id].lo, hi = t[id].hi, S = hi-lo;
        if( S>=2*M && S>=2*o.step && qword(lo)+M<=hi-M ) {
          Cut c;
          c.id = id; c.first = lo+M; c.np = uint((qword(hi-M)-c.first)/o.step+1);
          cs.push_back(std::move(c));
        } else leaves.push_back(id);
      }
      run(int(leaves.size()), [&](int j) {
        Node& nd = t[leaves[j]];
        memset(nd.h, 0, sizeof(nd.h));
        for( uint i = nd.lo; i<nd.hi; i++ ) nd.h[d[i]]++;
      });
      // the histograms at the pieces' starts; the whole node's
      run(int(cs.size()), [&](int j) {
        Cut& c = cs[j];
        Node& nd = t[c.id];
        const uint np = (c.np+SEG_PTS-1)/SEG_PTS;
        c.at.assign(size_t(np)*256, 0);
        c.left.resize(c.np); c.right.resize(c.np);
        uint h[256] = {}, i = nd.lo;
        for( uint q = 0; q<np; q++ ) {
          for( const uint e = c.first+q*SEG_PTS*o.step; i<e; i++ ) h[d[i]]++;
          memcpy(&c.at[size_t(q)*256], h, sizeof(h));
        }
        for( ; i<nd.hi; i++ ) h[d[i]]++;
        memcpy(nd.h, h, sizeof(h));
      });
      struct Job { int c; uint q; bool fwd; };
      std::vector<Job> jobs;
      for( int j = 0; j<int(cs.size()); j++ ) for( uint q = 0; q*SEG_PTS<cs[j].np; q++ ) { jobs.push_back({j, q, true}); jobs.push_back({j, q, false}); }
      run(int(jobs.size()), [&](int k) {
        Cut& c = cs[jobs[k].c];
        const Node& nd = t[c.id];
        const uint p0 = jobs[k].q*SEG_PTS, p1 = std::min(c.np, p0+SEG_PTS), st = o.step;
        auto pt = [&](uint p) { return c.first+p*st; };
        uint h[256];
        Hist hs;
        if( jobs[k].fwd ) {
          hs.Init(&c.at[size_t(jobs[k].q)*256]);
          for( uint p = p0; p<p1; p++ ) { if( p>p0 ) hs.Add(d+pt(p-1), st); c.left[p] = hs.Bits(); }
        } else {
          // from the node's end: its counts less those before the last point
          const uint e = pt(p1-1);
          memcpy(h, &c.at[size_t(jobs[k].q)*256], sizeof(h));
          for( uint i = pt(p0); i<e; i++ ) h[d[i]]++;
          for( int s = 0; s<256; s++ ) h[s] = nd.h[s]-h[s];
          hs.Init(h);
          for( uint p = p1; p-->p0; ) { if( p<p1-1 ) hs.Add(d+pt(p), st); c.right[p] = hs.Bits(); }
        }
      });
      std::vector<int> next;
      for( Cut& c : cs ) {
        size_t best = 0;
        for( size_t p = 1; p<c.np; p++ )
          if( c.left[p]+c.right[p]<c.left[best]+c.right[best] ) best = p;
        const uint cut = c.first+uint(best)*o.step, lo = t[c.id].lo, hi = t[c.id].hi;
        const int l = int(t.size());
        t.resize(t.size()+2);
        t[l].lo = lo; t[l].hi = cut; t[l+1].lo = cut; t[l+1].hi = hi;
        t[c.id].l = l; t[c.id].r = l+1;
        next.push_back(l); next.push_back(l+1);
      }
      level.swap(next);
    }
  }

  // phase 2; the node's cost
  double Prune(int id) {
    Node& nd = t[id];
    const double own = 8*o.M+O0Bits(nd.h, nd.hi-nd.lo);
    if( nd.l<0 ) return own;
    const double kids = Prune(nd.l)+Prune(nd.r);
    if( kids<own || t[id].hi-t[id].lo>o.cap ) return kids;
    t[id].l = t[id].r = -1;
    return own;
  }

  void Leaves(int id, std::vector<std::pair<uint, uint>>& out) const {
    if( t[id].l<0 ) { out.push_back({t[id].lo, t[id].hi}); return; }
    Leaves(t[id].l, out);
    Leaves(t[id].r, out);
  }
};

static std::vector<std::pair<uint, uint>> SegmentFile(const byte* d, uint n, const SegOpt& o, Pool* pool = 0) {
  std::vector<std::pair<uint, uint>> out;
  if( !n ) return out;
  SegTree T;
  T.d = d; T.o = o;
  T.Split(n, pool);
  T.Prune(0);
  T.Leaves(0, out);
  return out;
}

// Agglomerative clustering: merge the pair whose merge costs least,
// Delta = n_ab*H_ab - n_a*H_a - n_b*H_b bits (a size-weighted Jensen-Shannon
// divergence), while Delta is below the 8*M bits a model costs and the merged
// size stays under the cap.
static std::vector<std::vector<Piece>> Cluster(const std::vector<Piece>& ps,
    const std::vector<std::vector<byte>>& files, const SegOpt& o) {
  const int n = (int)ps.size();
  std::vector<std::vector<Piece>> cl(n);
  std::vector<std::vector<uint>> h(n, std::vector<uint>(256, 0));
  std::vector<qword> sz(n);
  std::vector<double> hb(n);
  std::vector<char> alive(n, 1);
  for( int i = 0; i<n; i++ ) {
    cl[i].push_back(ps[i]);
    const byte* d = files[ps[i].file].data()+ps[i].off;
    for( uint j = 0; j<ps[i].len; j++ ) h[i][d[j]]++;
    sz[i] = ps[i].len;
    hb[i] = O0Bits(h[i].data(), sz[i]);
  }
  auto delta = [&](int a, int b) {
    if( sz[a]+sz[b]>o.cap ) return 1e300;
    uint c[256];
    for( int i = 0; i<256; i++ ) c[i] = h[a][i]+h[b][i];
    return O0Bits(c, sz[a]+sz[b])-hb[a]-hb[b];
  };
  std::vector<double> D(size_t(n)*n, 1e300);
  for( int a = 0; a<n; a++ ) for( int b = a+1; b<n; b++ ) D[size_t(a)*n+b] = delta(a, b);
  for(;;) {
    int ba = -1, bb = -1;
    double best = 8*o.M;
    for( int a = 0; a<n; a++ ) if( alive[a] )
      for( int b = a+1; b<n; b++ ) if( alive[b] && D[size_t(a)*n+b]<best )
        best = D[size_t(a)*n+b], ba = a, bb = b;
    if( ba<0 ) break;
    for( int i = 0; i<256; i++ ) h[ba][i] += h[bb][i];
    sz[ba] += sz[bb];
    hb[ba] = O0Bits(h[ba].data(), sz[ba]);
    cl[ba].insert(cl[ba].end(), cl[bb].begin(), cl[bb].end());
    alive[bb] = 0;
    for( int x = 0; x<n; x++ ) if( alive[x] && x!=ba ) {
      int a = std::min(x, ba), b = std::max(x, ba);
      D[size_t(a)*n+b] = delta(a, b);
    }
  }
  std::vector<std::vector<Piece>> out;
  for( int i = 0; i<n; i++ ) if( alive[i] ) {
    std::sort(cl[i].begin(), cl[i].end(), [](const Piece& a, const Piece& b) {
      return a.file!=b.file ? a.file<b.file : a.off<b.off; });
    out.push_back(cl[i]);
  }
  return out;
}
