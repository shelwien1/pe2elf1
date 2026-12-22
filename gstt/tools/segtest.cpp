// segtest: the segmentation of document FIG. 6 - 12000 + 8000 bytes drawn
// from two Gaussians, order-0 proxy, M = 3000 - and a clustering check on
// pieces drawn from two distributions.
#include "../common.inc"
#include "../seg.inc"

static void Gauss(std::vector<byte>& d, int n, double mu, double sd, Rng& r) {
  for( int i = 0; i<n; i++ ) {
    int v = (int)lround(mu+sd*r.normal());
    d.push_back(byte(std::min(255, std::max(0, v))));
  }
}

int main() {
  Rng r(5);
  SegOpt o;
  o.M = 3000;
  o.step = 1;
  // FIG. 6: the cut lands at 12000, and pruning then rejects it (it saves
  // about 2400 B of data but costs a second 3000 B model)
  {
    std::vector<byte> d;
    Gauss(d, 12000, 100, 10, r);
    Gauss(d, 8000, 140, 10, r);
    SegTree T;
    T.d = d.data(); T.o = o;
    int root = T.Split(0, (uint)d.size());
    printf("FIG6: first cut at %u (expected 12000)\n", T.t[T.t[root].l].hi);
    uint c[256] = {0};
    for( byte x : d ) c[x]++;
    double whole = O0Bits(c, d.size())/8+o.M;
    memset(c, 0, sizeof(c));
    for( int i = 0; i<12000; i++ ) c[d[i]]++;
    double left = O0Bits(c, 12000)/8+o.M;
    memset(c, 0, sizeof(c));
    for( int i = 12000; i<20000; i++ ) c[d[i]]++;
    double right = O0Bits(c, 8000)/8+o.M;
    printf("FIG6: uncut %.0f B, left %.0f B + right %.0f B = %.0f B\n", whole, left, right, left+right);
    auto seg = SegmentFile(d.data(), (uint)d.size(), o);
    printf("FIG6: %zu segment(s) after pruning (expected 1)\n", seg.size());
  }
  // two long, very different halves: the split must survive pruning
  {
    std::vector<byte> d;
    Gauss(d, 60000, 60, 5, r);
    Gauss(d, 60000, 190, 40, r);
    auto seg = SegmentFile(d.data(), (uint)d.size(), o);
    printf("halves: %zu segment(s):", seg.size());
    for( auto& s : seg ) printf(" [%u,%u)", s.first, s.second);
    printf(" (expected a cut at 60000)\n");
  }
  // clustering: six small files from two distributions -> two clusters
  {
    std::vector<std::vector<byte>> files(6);
    for( int f = 0; f<6; f++ ) Gauss(files[f], 5000, f%2 ? 200 : 50, 8, r);
    std::vector<Piece> ps;
    for( uint f = 0; f<6; f++ ) ps.push_back({f, 0, 5000});
    auto cl = Cluster(ps, files, o);
    printf("cluster: %zu clusters:", cl.size());
    for( auto& c : cl ) { printf(" {"); for( auto& p : c ) printf(" %u", p.file); printf(" }"); }
    printf(" (expected {0 2 4} {1 3 5})\n");
  }
  return 0;
}
