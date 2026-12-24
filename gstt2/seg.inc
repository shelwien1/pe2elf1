// seg.inc - which bytes share a model (document 5.2, 5.3).
//
// Large files are cut top-down where the byte statistics change and the cuts
// are pruned bottom-up; small pieces (whole small files included) are then
// merged agglomeratively.  Both use the size of a segment as
//     C(segment) = M + proxy(data)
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

// adaptive order-1 code length (order-0 escape blend), a "small custom
// entropy coder" that, unlike an empirical entropy, pays for what it learns
static double O1Adaptive(const byte* d, uint n) {
  std::vector<uint> c1(65536, 0), t1(256, 0), c0(256, 0);
  double bits = 0;
  uint t0 = 0, prev = 0;
  for( uint i = 0; i<n; i++ ) {
    const uint c = d[i];
    const double p0 = (c0[c]+0.4)/(t0+0.4*256);
    const double p = (c1[prev*256+c]+2.0*p0)/(t1[prev]+2.0);
    bits -= log2(p);
    c1[prev*256+c]++; t1[prev]++; c0[c]++; t0++;
    prev = c;
  }
  return bits;
}

struct SegOpt {
  double M = 4000;        // model size estimate, bytes
  uint step = 256;        // cut candidates every `step` bytes
  uint cap = 4u<<20;      // largest segment
  int proxy = 0;          // pruning proxy: 0 order-0, 1 adaptive order-1
};

struct SegTree {
  struct Node { uint lo, hi; int l, r; double cost; };
  std::vector<Node> t;
  const byte* d;
  SegOpt o;

  double Proxy(uint lo, uint hi) {
    if( o.proxy==1 ) return O1Adaptive(d+lo, hi-lo);
    uint c[256] = {0};
    for( uint i = lo; i<hi; i++ ) c[d[i]]++;
    return O0Bits(c, hi-lo);
  }

  // phase 1: maximal segmentation, no gain test (a cut that does not pay may
  // enable deeper ones that do)
  int Split(uint lo, uint hi) {
    int id = (int)t.size();
    t.push_back({lo, hi, -1, -1, 0});
    const uint S = hi-lo, M = (uint)ceil(o.M);
    if( S<2*M || S<2*o.step ) return id;
    std::vector<double> left, right;
    std::vector<uint> pts;
    for( uint i = lo+M; i<=hi-M; i += o.step ) pts.push_back(i);
    if( pts.empty() ) return id;
    uint c[256] = {0};
    left.resize(pts.size());
    right.resize(pts.size());
    uint j = lo;
    for( size_t p = 0; p<pts.size(); p++ ) {
      for( ; j<pts[p]; j++ ) c[d[j]]++;
      left[p] = O0Bits(c, pts[p]-lo);
    }
    memset(c, 0, sizeof(c));
    j = hi;
    for( size_t p = pts.size(); p-->0; ) {
      for( ; j>pts[p]; ) c[d[--j]]++;
      right[p] = O0Bits(c, hi-pts[p]);
    }
    size_t best = 0;
    for( size_t p = 1; p<pts.size(); p++ )
      if( left[p]+right[p]<left[best]+right[best] ) best = p;
    const uint cut = pts[best];
    int l = Split(lo, cut), r = Split(cut, hi);
    t[id].l = l; t[id].r = r;
    return id;
  }

  // phase 2: keep a split only where the children beat the parent
  double Prune(int id) {
    Node& nd = t[id];
    double own = 8*o.M+Proxy(nd.lo, nd.hi);
    if( nd.l<0 ) return t[id].cost = own;
    double kids = Prune(t[id].l)+Prune(t[id].r);
    if( kids<own || t[id].hi-t[id].lo>o.cap ) return t[id].cost = kids;
    t[id].l = t[id].r = -1;
    return t[id].cost = own;
  }

  void Leaves(int id, std::vector<std::pair<uint, uint>>& out) {
    if( t[id].l<0 ) { out.push_back({t[id].lo, t[id].hi}); return; }
    Leaves(t[id].l, out);
    Leaves(t[id].r, out);
  }
};

static std::vector<std::pair<uint, uint>> SegmentFile(const byte* d, uint n, const SegOpt& o) {
  std::vector<std::pair<uint, uint>> out;
  if( !n ) return out;
  SegTree T;
  T.d = d; T.o = o;
  int root = T.Split(0, n);
  T.Prune(root);
  T.Leaves(root, out);
  return out;
}

// Agglomerative clustering: merge the pair whose merge costs least,
// Delta = n_ab*H_ab - n_a*H_a - n_b*H_b bits (a size-weighted Jensen-Shannon
// divergence), while Delta is below the 8*M bits a model costs and the merged
// size stays under the cap (document G14).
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
