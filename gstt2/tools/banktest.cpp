// banktest file [ctx names] [key=value...]: the bank alone, cost and round trip
#include "../common.inc"
#include "../progress.inc"
#include "../pool.inc"
#include "../ac.inc"
#include "../tabs.inc"
#include "../net.inc"
#include "../bank.inc"
#include "../x86.inc"
static std::vector<byte> Rf(const char* p) { std::vector<byte> d; FILE* f = fopen(p, "rb"); if( !f ) die("open %s", p); byte b[65536]; size_t k; while( (k = fread(b, 1, 65536, f))>0 ) d.insert(d.end(), b, b+k); fclose(f); return d; }
int main(int ac, char** av) {
  auto d = Rf(av[1]);
  BankCfg c;
  int nl = 256, nt = 4, rt = 0;
  std::string s = av[2];
  for( int i = 3; i<ac; i++ ) { const char* e = strchr(av[i], '=')+1; const int v = atoi(e); if( !strncmp(av[i], "lr=", 3) ) c.lr = v; if( !strncmp(av[i], "lr2=", 4) ) c.lr2 = v; if( !strncmp(av[i], "B=", 2) ) c.B = v; if( !strncmp(av[i], "R=", 2) ) c.R = v; if( !strncmp(av[i], "tb=", 3) ) c.tb = v; if( !strncmp(av[i], "nl=", 3) ) nl = v; if( !strncmp(av[i], "t=", 2) ) nt = v; if( !strncmp(av[i], "rt=", 3) ) rt = v; }
  for( size_t b = 0; b<s.size(); ) { size_t e = std::min(s.find(' ', b), s.size()); std::string k = s.substr(b, e-b); int f = -1; for( int j = 0; j<BK_POOL; j++ ) if( k==kPool[j] ) f = j; if( f<0 ) die("no context %s", k.c_str()); c.ctx.push_back(f); b = e+1; }
  const uint n = d.size(); c.csize = (n+nl-1)/nl;
  Pool pool; pool.Init(nt);
  byte mask[256] = {}; for( byte x : d ) mask[x] = 1; if( getenv("FULL") ) memset(mask, 1, 256); Tree tr; tr.Build(mask); printf("coded nodes %d\n", tr.nn);
  double t0 = wall();
  std::unique_ptr<Bank> B(new Bank(c, n, tr));
  double t1 = wall();
  B->Run<0>(d.data(), pool, nt);
  printf("%s: %.0f B  init %.2fs run %.2fs\n", av[1], B->Cost()/8, t1-t0, wall()-t1);
  if( rt ) {
    B.reset(new Bank(c, n, tr)); std::vector<std::vector<byte>> o(B->nl);
    for( int b = 0; b<B->nl; b++ ) B->L[b].enc.Start(&o[b]);
    B->Run<1>(d.data(), pool, nt); size_t z = 0;
    for( int b = 0; b<B->nl; b++ ) { B->L[b].enc.Finish(); z += o[b].size(); }
    std::vector<byte> r(n);
    B.reset(new Bank(c, n, tr)); for( int b = 0; b<B->nl; b++ ) B->L[b].dec.Start(o[b].data(), o[b].data()+o[b].size());
    t1 = wall(); B->Run<2>(r.data(), pool, nt == 1 ? 1 : nt);
    printf("coded %zu, decode %.2fs %s\n", z, wall()-t1, r==d ? "OK" : "MISMATCH");
  }
}
