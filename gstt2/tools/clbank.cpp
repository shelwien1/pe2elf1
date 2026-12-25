// clbank device file "contexts" [key=value...]: the bank on a device against
// the host's: cost, code and decoding must be the same.  net=1: with a
// network of random weights (net=2: weights that fit a byte; 3: but for the gate's)
#include "../common.inc"
#include "../progress.inc"
#include "../relaunch.inc"
#include "../pool.inc"
#include "../ac.inc"
#include "../tabs.inc"
#include "../net.inc"
#include "../bank.inc"
#include "../ocl.inc"
#include "../bank_cl.inc"
static std::vector<byte> Rf(const char* p) { std::vector<byte> d; FILE* f = fopen(p, "rb"); if( !f ) die("open %s", p); byte b[65536]; size_t k; while( (k = fread(b, 1, 65536, f))>0 ) d.insert(d.end(), b, b+k); fclose(f); return d; }
int main(int ac, char** av) {
  auto d = Rf(av[2]);
  BankCfg c;
  c.tb = 16;
  int nl = 256, rn = 0, size = 0, verb = 0, h = 64, e = 32;
  uint steps = ~0u;               // steps=N: the costs over every lane's first N bytes, without st
  const std::string s = av[3];
  for( int i = 4; i<ac; i++ ) {
    const char* q = strchr(av[i], '=');
    const std::string k(av[i], q-av[i]);
    const int v = atoi(q+1);
    if( k=="nl" ) nl = v; else if( k=="B" ) c.B = v; else if( k=="R" ) c.R = v; else if( k=="tb" ) c.tb = v; else if( k=="net" ) rn = v; else if( k=="n" ) size = v; else if( k=="v" ) verb = v;
    else if( k=="steps" ) steps = uint(v);
    else if( k=="h" ) h = v; else if( k=="e" ) e = v; else die("%s?", av[i]);
  }
  for( size_t b = 0; b<s.size(); ) { size_t z = std::min(s.find(' ', b), s.size()); const std::string k = s.substr(b, z-b); int f = -1; for( int j = 0; j<BK_POOL; j++ ) if( k==kPool[j] ) f = j; if( f<0 ) die("no context %s", k.c_str()); c.ctx.push_back(byte(f)); b = z+1; }
  if( size && size<int(d.size()) ) d.resize(size);
  const uint n = uint(d.size());
  c.csize = NChunks(n, nl);
  Pool pool; pool.Init(4);
  byte mask[256] = {}; for( byte x : d ) mask[x] = 1; Tree tr; tr.Build(mask);
  NetInt net;
  if( rn ) {
    net.c.A = tr.A; net.c.nn = tr.nn; net.c.h = h; net.c.e = e;
    Rng r(5);
    for( int k = 0; k<NT_N; k++ ) { net.q[k].resize(net.c.Size(k)); for( int& x : net.q[k] ) x = rn==3 && k==NT_G ? int(r.next()%4095)-2047 : rn>=2 ? int(r.next()%255)-127 : int(r.next()%401)-200; net.M[k] = k==NT_E ? 0 : rn==3 && k==NT_G ? 2000 : k==NT_V || k==NT_G || k==NT_VB || k==NT_GB ? 20000 : 60000; }
    net.Prep();
  }
  const NetInt* np = rn ? &net : 0;
  OclDev dev;
  if( !dev.Open(atoi(av[1]), verb) ) return 1;
  g_ocl = &dev;
  BankCl* C = DevBank();
  if( !C ) die("the device is not used (GSTT2_CL_W)");
  int bad = 0;
  // the host
  double t = wall();
  std::unique_ptr<Bank> B(new Bank(c, n, tr, np));
  const int hl = B->nl;
  std::vector<std::vector<byte>> o(hl), o2;
  std::vector<short> du(size_t(n)*8), du2(size_t(n)*8);
  if( steps==~0u ) B->dump = du.data();
  B->Run<0>(d.data(), pool, 4, steps);
  const double cost = B->Cost();
  if( steps!=~0u ) {
    const double t1 = wall();
    double dc = 0;
    if( !C->Run(0, c, d.data(), n, tr, np, steps, 0, {}, 0, 0, &dc) ) die("cost: not run");
    bad = fabs(dc-cost)>cost*1e-4+64;
    printf("%s W=%d nl=%d, %u steps: host %.0f B (%.1fs), device %.0f B (%.2fs)%s\n", av[2], C->W, hl, steps, cost/8, t1-t, dc/8, C->run_s, bad ? "  FAILED" : "");
    g_bankcl.reset();
    return bad;
  }
  B.reset(new Bank(c, n, tr, np));
  for( int b = 0; b<hl; b++ ) B->L[b].enc.Start(&o[b]);
  B->Run<1>(d.data(), pool, 4);
  std::vector<byte> code;
  std::vector<uint> len;
  for( int b = 0; b<hl; b++ ) { B->L[b].enc.Finish(); code.insert(code.end(), o[b].begin(), o[b].end()); len.push_back(uint(o[b].size())); }
  const double t1 = wall();
  double dc = 0;
  if( !C->Run(0, c, d.data(), n, tr, np, ~0u, 0, len, 0, du2.data(), &dc) ) die("cost: not run");
  const double r0 = C->run_s;
  size_t nd = 0;
  for( size_t k = 0; k<du.size(); k++ ) nd += du[k]!=du2[k] && tr.id[(256|d[k/8])>>(8-k%8)]>=0;
  if( nd ) {                                     // where it starts
    uint bt = ~0u, bl = 0, bb = 0;
    for( size_t k = 0; k<du.size(); k++ ) if( du[k]!=du2[k] && tr.id[(256|d[k/8])>>(8-k%8)]>=0 ) { const uint i = uint(k/8), t = i%c.csize; if( t<bt ) { bt = t; bl = i/c.csize; bb = k%8; } }
    printf("first at step %u, lane %u, bit %u: host %d, device %d\n", bt, bl, bb, du[(size_t(bl)*c.csize+bt)*8+bb], du2[(size_t(bl)*c.csize+bt)*8+bb]);
  }
  bad |= nd!=0 || fabs(dc-cost)>cost*1e-4+64;
  if( !C->Run(1, c, d.data(), n, tr, np, ~0u, 0, len, &o2, 0, 0) ) die("encode: not run");
  const double r1 = C->run_s;
  bad |= o!=o2;
  code.resize(code.size()+16);
  std::vector<byte> r(n);
  if( !C->Run(2, c, r.data(), n, tr, np, ~0u, code.data(), len, 0, 0, 0) ) die("decode: not run");
  bad |= r!=d;
  printf("%s W=%d nl=%d: host %.0f B (%.1fs), device %.0f B, dump %zu differ, code %s, decode %s; %.2f %.2f %.2f s%s\n", av[2], C->W, hl, cost/8, t1-t, dc/8, nd, o==o2 ? "same" : "DIFFERS", r==d ? "OK" : "WRONG",
         r0, r1, C->run_s, bad ? "  FAILED" : "");
  if( verb ) dev.Report(stdout);
  g_bankcl.reset();
  return bad;
}
