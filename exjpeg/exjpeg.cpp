// exjpeg - lossless conversion of decoded-JPEG BMPs back to JPEG + difference metainfo
//   exjpeg c [options] input.bmp output.jpg [output.dif]
//   exjpeg d [options] output.jpg [output.dif] restored.bmp
#include "search.hpp"

int g_threads = int(std::min(16u, std::max(1u, std::thread::hardware_concurrency())));
int g_verbose = 0;
static int o_effort=1; static bool o_force=false;

static Bytes load( const char* name ) {
  FILE* f=fopen(name, "rb"); if( !f ) fail(std::string("cannot open ")+name);
  Bytes b; b.resize(1<<16); size_t n=0, k; while( (k=fread(&b[n], 1, b.size()-n, f))>0 ) if( (n+=k)==b.size() ) b.resize(n*2);
  bool e=ferror(f)!=0; fclose(f); if( e ) fail(std::string("cannot read ")+name); b.resize(n); return b;
}

static void save( const char* name, const Bytes& b ) {
  FILE* f=fopen(name, "wb"); if( !f ) fail(std::string("cannot create ")+name);
  bool ok=fwrite(b.data(), 1, b.size(), f)==b.size(); ok&=fclose(f)==0; if( !ok ) { remove(name); fail(std::string("cannot write ")+name); }
}

static void p32( Bytes& b, u32 v ) {
  for( int i=0; i<4; i++ ) b.push_back(byte(v>>(i*8)));
}

static const byte DIF_MAGIC[4]={'E', 'X', 'J', 'D'};

// metainfo payload: version, CRC32 of the BMP, coded fields and residual
static Bytes pack_meta( Params P, Bmp B, Meta M, const std::vector<byte>& samples, const std::vector<byte>& pred, u32 crc ) {
  Bytes o; o.push_back(META_VERSION); p32(o, crc);
  Coder C(o); MetaCodec K(C); int W=B.W, H=B.H; K.fields(P, B, M);
  std::vector<byte> s=samples; K.residual(s, pred, W, H, P.nc, M.ox, M.oy); C.flush(); return o;
}

static std::vector<byte> crop( const Params& P, const std::vector<byte>& a, int ox, int oy, int W, int H ) {
  std::vector<byte> r(size_t(W)*H*P.nc); for( int y=0; y<H; y++ ) memcpy(&r[size_t(y)*W*P.nc], &a[(size_t(y+oy)*P.W+ox)*P.nc], size_t(W)*P.nc); return r;
}

static Bytes restore( const Bytes& jpg, const Bytes* dif ) {
  JpegImage J=read_jpeg(jpg); Bytes m;
  if( dif ) {
    if( dif->size()<13||memcmp(dif->data(), DIF_MAGIC, 4) ) fail("not an exjpeg .dif file");
    if( Bmp::g32(&(*dif)[4])!=crc32(jpg.data(), jpg.size()) ) fail("the .dif file belongs to a different JPEG"); m.assign(dif->begin()+8, dif->end());
  } else { m=J.meta; if( m.empty() ) fail("no exjpeg metainfo inside of the JPEG (separate .dif file?)"); }
  if( m.size()<6||m[0]!=META_VERSION ) fail("unsupported metainfo version");
  u32 crc=Bmp::g32(&m[1]); Bmp B; Meta M; Coder C(m, 5); MetaCodec K(C); K.fields(J.P, B, M);
  std::vector<byte> full; predict(J.P, J.K, full);
  std::vector<byte> pred=crop(J.P, full, M.ox, M.oy, B.W, B.H), s; K.residual(s, pred, B.W, B.H, J.P.nc, M.ox, M.oy);
  if( M.gray3 ) { B.px.resize(s.size()*3); for( size_t i=0; i<s.size(); i++ ) B.px[i*3]=B.px[i*3+1]=B.px[i*3+2]=s[i]; } else B.px.swap(s);
  Bytes f=B.build(); if( crc32(f.data(), f.size())!=crc ) fail("checksum mismatch, the files are damaged");
  return f;
}

static int cmd_c( const char* in, const char* out, const char* dif ) {
  Bytes f=load(in); Bmp B; B.parse(f); Meta M;
  std::vector<byte> s=B.px; int nc=B.nc;
  if( nc==3 ) { bool g=true; for( size_t i=0; i<s.size()&&g; i+=3 ) g=s[i]==s[i+1]&&s[i]==s[i+2]; if( g ) { M.gray3=true; nc=1; for( size_t i=0; i<s.size()/3; i++ ) s[i]=s[i*3]; s.resize(s.size()/3); } }
  Found F=Search(B.W, B.H, nc, s.data(), o_effort).run(); const Analyzer& A=*F.a;
  size_t total=s.size();
  M.ox=A.ox; M.oy=A.oy;
  JpegImage J; J.P=A.P; for( int c=0; c<nc; c++ ) J.K[c]=A.K[c];
  Bytes m=pack_meta(A.P, B, M, s, crop(A.P, A.pred, A.ox, A.oy, B.W, B.H), crc32(f.data(), f.size())), jpg, d;
  if( dif ) { jpg=write_jpeg(J, Bytes()); d.assign(DIF_MAGIC, DIF_MAGIC+4); p32(d, crc32(jpg.data(), jpg.size())); d.insert(d.end(), m.begin(), m.end()); } else jpg=write_jpeg(J, m);
  if( A.evidence<1.0&&(A.bad>total/2||jpg.size()+d.size()>=f.size())&&!o_force ) { fprintf(stderr, "exjpeg: %s does not look like a decoded JPEG (use -f to convert it anyway)\n", in); return 2; }
  if( restore(jpg, dif?&d:nullptr)!=f ) fail("internal error: verification failed, nothing written");
  save(out, jpg); if( dif ) save(dif, d);
  const Params& P=A.P; char q[64]; auto ql=[&]( int c ) {
                                              static char t[2][16]; snprintf(t[c?1:0], 16, A.quality[c]>0?"%d":A.quality[c]<0?"any":"custom", A.quality[c]); return t[c?1:0];
                                            };
  if( nc==3&&P.color!=COL_RGB ) snprintf(q, sizeof q, "%s/%s", ql(0), ql(1)); else snprintf(q, sizeof q, "%s", ql(0));
  printf("%s: %zu -> %zu%s", in, f.size(), jpg.size()+d.size(), dif?"":" bytes");
  if( dif ) printf(" bytes (jpeg %zu, dif %zu)", jpg.size(), d.size()); else printf(" (metainfo %zu)", m.size());
  printf("\n  %s, quality %s, idct %s", col_name[P.color], q, idct_name[P.idct]);
  if( nc==3&&P.color!=COL_RGB ) printf(", chroma %dx%d %s", P.hs, P.vs, P.hs*P.vs>1?ups_name[P.ups]:"");
  if( A.ox|A.oy ) printf(", grid offset %d,%d", A.ox, A.oy);
  printf("\n  %zu of %zu samples differ from the decoded JPEG\n", A.bad, total);
  return 0;
}

static int usage() {
  fputs("exjpeg - lossless conversion of BMPs decoded from JPEG back to JPEG\n\n"
        "  exjpeg c [options] input.bmp output.jpg [output.dif]\n"
        "  exjpeg d [options] output.jpg [output.dif] restored.bmp\n\n"
        "Without output.dif the metainfo is stored inside of the JPEG (APP15 marker).\n\n"
        "  -e<0..3>  search effort (default 1)\n"
        "  -f        convert even if the image does not look like a decoded JPEG\n"
        "  -t<n>     number of threads\n"
        "  -v        show details of the analysis\n", stderr);
  return 1;
}

int main( int argc, char** argv ) {
  if( argc<2||strlen(argv[1])!=1||!strchr("cd", argv[1][0]) ) return usage();
  std::vector<const char*> a; bool opt=true;
  for( int i=2; i<argc; i++ ) {
    const char* s=argv[i];
    if( opt&&!strcmp(s, "--") ) { opt=false; continue; }
    if( !opt||s[0]!='-'||!s[1] ) { a.push_back(s); continue; }
    if( s[1]=='v'&&!s[2] ) g_verbose++; else if( s[1]=='f'&&!s[2] ) o_force=true;
    else if( s[1]=='e'&&s[2]>='0'&&s[2]<='3'&&!s[3] ) o_effort=s[2]-'0';
    else if( s[1]=='t'&&atoi(s+2)>0 ) g_threads=std::min(256, atoi(s+2));
    else { fprintf(stderr, "exjpeg: unknown option %s\n", s); return usage(); } }
  if( a.size()<2||a.size()>3 ) return usage();
  try {
    if( argv[1][0]=='c' ) return cmd_c(a[0], a[1], a.size()>2?a[2]:nullptr);
    Bytes j=load(a[0]), d; if( a.size()>2 ) d=load(a[1]);
    save(a.back(), restore(j, a.size()>2?&d:nullptr)); return 0;
  } catch( std::bad_alloc& ) { fputs("exjpeg: out of memory\n", stderr); } catch( std::exception& e ) { fprintf(stderr, "exjpeg: %s\n", e.what()); }
  return 1;
}
