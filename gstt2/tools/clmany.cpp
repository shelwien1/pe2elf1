// clmany device file "contexts" [key=value...]: several segments decoded at
// once on a device (many_cl.inc) against the file, which the host has coded.
// segs=N: so many of n bytes, each a bit shorter than the one before; the rest
// as clbank's
#define main gstt2_main
#include "../gstt2.cpp"
#undef main
static std::vector<byte> Rf(const char* p) { std::vector<byte> d; FILE* f = fopen(p, "rb"); if( !f ) die("open %s", p); byte b[65536]; size_t k; while( (k = fread(b, 1, 65536, f))>0 ) d.insert(d.end(), b, b+k); fclose(f); return d; }
int main(int ac, char** av) {
  auto d = Rf(av[2]);
  BankCfg c;
  c.tb = 16;
  int segs = 2, nl = 256, rn = 0, size = 0, verb = 0, h = 64, e = 32;

  const std::string s = av[3];
  for( int i = 4; i<ac; i++ ) {
    const char* q = strchr(av[i], '=');
    const std::string k(av[i], q-av[i]);
    const int v = atoi(q+1);
    if( k=="segs" ) segs = v; else if( k=="gt" ) c.gt = v; else if( k=="gn" ) c.gn = v; else if( k=="nl" ) nl = v; else if( k=="B" ) c.B = v; else if( k=="R" ) c.R = v; else if( k=="tb" ) c.tb = v; else if( k=="net" ) rn = v; else if( k=="n" ) size = v; else if( k=="v" ) verb = v;
    else if( k=="lr" ) c.lr = v; else if( k=="lr2" ) c.lr2 = v; else if( k=="wide" ) c.wide = v;

    else if( k=="h" ) h = v; else if( k=="e" ) e = v; else die("%s?", av[i]);
  }
  for( size_t b = 0; b<s.size(); ) { size_t z = std::min(s.find(' ', b), s.size()); const std::string k = s.substr(b, z-b); int f = -1; for( int j = 0; j<BK_POOL; j++ ) if( k==kPool[j] ) f = j; if( f<0 ) die("no context %s", k.c_str()); c.ctx.push_back(byte(f)); b = z+1; }
  if( !size ) size = int(d.size())/segs;
  Pool pool; pool.Init(4);
  struct SegT { uint n; BankCfg c; Tree tr; NetInt net; std::vector<byte> code, r; std::vector<uint> len; const byte* d; };
  std::vector<SegT> v(segs);
  std::vector<ManyCl::Job> js;
  size_t at = 0;
  double t = wall();
  size_t sum = 0;
  for( int s = 0; s<segs; s++ ) {
    SegT& g = v[s];
    g.n = uint(std::min(size_t(size-s*(size/100+1)), d.size()-at));
    g.d = &d[at]; at += g.n;
    g.c = c; g.c.csize = NChunks(g.n, nl);
    byte mask[256] = {}; for( uint i = 0; i<g.n; i++ ) mask[g.d[i]] = 1;
    g.tr.Build(mask);
    if( rn ) {
      NetInt& net = g.net;
      net.c.A = g.tr.A; net.c.nn = g.tr.nn; net.c.h = h; net.c.e = e;
      Rng r(5+s);
      for( int k = 0; k<NT_N; k++ ) { net.q[k].resize(net.c.Size(k)); for( int& x : net.q[k] ) x = rn==3 && k==NT_G ? int(r.next()%4095)-2047 : int(r.next()%255)-127; net.M[k] = k==NT_E ? 0 : rn==3 && k==NT_G ? 2000 : k==NT_V || k==NT_G || k==NT_VB || k==NT_GB ? 20000 : 60000; }
      net.Prep();
    }
    std::vector<std::vector<byte>> o;
    std::vector<word> du(size_t(g.n)*8);
    Bank B(g.n, g.c, g.tr, pool);
    B.Costs(g.d, &g.c, 1, ~0u, du.data());
    CodeRecord(du, g.d, g.n, g.c.csize, g.tr, rn ? &g.net : 0, pool, o, "coding");
    for( auto& l : o ) { g.code.insert(g.code.end(), l.begin(), l.end()); g.len.push_back(uint(l.size())); }
    sum += g.code.size();
    g.code.resize(g.code.size()+16);
    g.r.assign(g.n, 0);
    Bank(g.n, g.c, g.tr, pool).Decode(g.r.data(), g.c, rn ? &g.net : 0, g.code.data(), g.len);
    if( memcmp(g.r.data(), g.d, g.n) ) die("the host decodes segment %d wrongly", s);
    g.r.assign(g.n, 0);
  }
  for( auto& g : v ) js.push_back({&g.c, g.r.data(), g.n, &g.tr, rn ? &g.net : 0, g.code.data(), &g.len});
  const double t1 = wall();
  OclDev dev;
  if( !dev.Open(atoi(av[1]), verb) ) return 1;
  int bad = 0;
  {
    ManyCl M(dev);
    for( auto& g : v ) if( !ManyCl::Can(dev, g.c, g.n, rn ? &g.net : 0) ) die("not for this decoder (GSTT2_CL_SEGS)");
    if( !M.Run(js) ) die("not run");
    for( int s = 0; s<segs; s++ ) {
      const SegT& g = v[s];
      uint t0 = ~0u, l0 = 0, nb = 0;
      for( uint i = 0; i<g.n; i++ ) if( g.d[i]!=g.r[i] ) { nb++; const uint x = i%g.c.csize; if( x<t0 ) { t0 = x; l0 = i/g.c.csize; } }
      if( nb ) printf("segment %d: %u of %u bytes differ, first at step %u, lane %u: %d, not %d\n", s, nb, g.n, t0, l0, g.r[l0*g.c.csize+t0], g.d[l0*g.c.csize+t0]);
      bad |= nb!=0;
    }
    printf("%s nl=%d, %d segments, %zu -> %zu B: host %.1f s, device %.2f s%s\n", av[2], nl, segs, at, sum, t1-t, M.run_s, bad ? "  FAILED" : ", OK");
    if( verb ) dev.Report(stdout);
  }
  return bad;
}
