// banktest file [ctx names] [key=value...]: the bank alone, cost and round trip
#define main gstt2_main
#include "../gstt2.cpp"
#undef main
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
  const double t0 = wall();
  Bank B(n, c, tr, pool);
  std::vector<word> rec(size_t(n)*8);
  const double z = B.Costs(d.data(), &c, 1, ~0u, rec.data())[0];
  printf("%s: %.0f B  %.2fs\n", av[1], z, wall()-t0);
  if( rt ) {
    std::vector<std::vector<byte>> o;
    const size_t k = CodeRecord(rec, d.data(), n, c.csize, tr, 0, pool, o, "coding");
    std::vector<byte> code, r(n);
    std::vector<uint> len;
    for( auto& l : o ) { code.insert(code.end(), l.begin(), l.end()); len.push_back(uint(l.size())); }
    const double t1 = wall();
    Bank(n, c, tr, pool).Decode(r.data(), c, 0, code.data(), len);
    printf("coded %zu, decode %.2fs %s\n", k, wall()-t1, r==d ? "OK" : "MISMATCH");
  }
}
