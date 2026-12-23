// clcheck: the OpenCL kernels against the host code, on one device.
//   clcheck N file [bytes] [epochs]
// 1. trains a few epochs on the host, then for the first windows of an
//    epoch compares the device's training gradient and loss with the host's
//    (float sums in another order: close, not equal);
// 2. exports the integer net and compares the device's codes (rnn_int_enc)
//    and single steps (rnn_int_step) with RnnInt::Step: they must be equal.
// Build: clang++ -std=c++17 -O2 -march=native -ffp-contract=off -pthread tools/clcheck.cpp -o clcheck -ldl
#include "../common.inc"
#include "../progress.inc"
#include "../vec.inc"
#include "../rc.inc"
#include "../net.inc"
#include "../train.inc"
#include "../intnet.inc"
#include "../rnn.inc"
#include "../ocl.inc"
#include "../rnn_cl.inc"

#if GSTT_OPENCL
int main(int argc, char** argv) {
  if( argc<3 ) { fprintf(stderr, "usage: clcheck device file [bytes] [epochs]\n"); return 1; }
  OclDev D;
  if( !D.Open(atoi(argv[1]), 1) ) return 1;
  g_ocl = &D;
  printf("device: %s\n", D.name.c_str());
  FILE* f = fopen(argv[2], "rb");
  if( !f ) return 1;
  std::vector<byte> d(argc>3 ? atoi(argv[3]) : 200000);
  d.resize(fread(d.data(), 1, d.size(), f));
  fclose(f);
  const uint n = (uint)d.size();
  byte idx[256] = {};
  int na = 0;
  { bool u[256] = {}; for( byte c : d ) u[c] = 1; for( int i = 0; i<256; i++ ) if( u[i] ) idx[i] = byte(na++); }
  Pool pool;
  pool.Init(4);
  RnnCfg cfg; cfg.A = na;
  RnnOpt ro; ro.epochs = argc>4 ? atoi(argv[4]) : 3; ro.verbose = 0; ro.ema = 0;
  const uint cs = std::max<uint>(1024, (n+63)/64);
  RnnTrainer tr(pool);
  tr.Setup(cfg, ro, d.data(), n, idx, cs);
  printf("%u bytes, A %d, %d lanes of %u, %d windows; training %d epochs on the host\n",
         n, na, tr.lanes, cs, tr.nT, ro.epochs);
  tr.Train("host");
  int bad = 0;

  // 1. gradients, windows 0..W-1 in order (the state carries across)
  std::unique_ptr<RnnTrainDev> dev(RnnMakeTrainDev(tr));
  if( !dev ) { printf("no training kernels\n"); return 1; }
  tr.Quantize();
  std::vector<float> gd(tr.NP), gh(tr.NP);
  double worst = 0;
  for( int w = 0; w<std::min(tr.nT, 6); w++ ) {
    const float invN = 1.0f/(tr.lanes*ro.T);
    double ld = 0;
    std::fill(gd.begin(), gd.end(), 0.0f);
    if( !dev->Grad(tr, w, w==0, invN, gd.data(), ld) ) { printf("device failed\n"); return 1; }
    for( auto& g : tr.G ) { std::fill(g.g.begin(), g.g.end(), 0.0f); g.loss = 0; }
    pool.Run(tr.groups, [&](int gi, int) { tr.Window(gi, w, w==0, invN); });
    std::fill(gh.begin(), gh.end(), 0.0f);
    double lh = 0;
    for( auto& g : tr.G ) { lh += g.loss; for( int i = 0; i<tr.NP; i++ ) gh[i] += g.g[i]; }
    double num = 0, den = 0, mx = 0;
    for( int i = 0; i<tr.NP; i++ ) {
      const double e = double(gd[i])-gh[i];
      num += e*e; den += double(gh[i])*gh[i];
      mx = std::max(mx, fabs(e));
    }
    const double rel = sqrt(num/std::max(den, 1e-30));
    worst = std::max(worst, rel);
    printf("  window %d: loss host %.3f device %.3f bits; gradient rel. L2 error %.2e, max abs %.2e\n",
           w, lh, ld, rel, mx);
    if( rel>1e-3 || fabs(lh-ld)>1e-4*std::max(1.0, lh) ) bad++;
  }
  // per tensor, the last window
  static const char* tn[] = {"E", "Zx", "Rx", "Cx", "Zh", "Rh", "Ch", "O", "Zb", "Rb", "Cb", "Ob", "S0"};
  printf("  per tensor:");
  for( int k = 0; k<RT_N; k++ ) {
    double num = 0, den = 0;
    for( int i = tr.off[k]; i<tr.off[k+1]; i++ ) { const double e = double(gd[i])-gh[i]; num += e*e; den += double(gh[i])*gh[i]; }
    printf(" %s %.1e", tn[k], den>0 ? sqrt(num/den) : sqrt(num));
  }
  printf("\n");
  dev.reset();

  // 2. integer inference
  RnnInt I0, I;
  tr.Export(I0);
  Wr mw;
  I0.Write(mw);
  Rd mr(mw.b.data(), mw.b.data()+mw.b.size());
  if( !I.Read(mr, na) ) { printf("model does not read back\n"); return 1; }
  std::vector<uint> res;
  const double t0 = wall();
  if( !RnnDevCodes(I, tr.seqidx.data(), n, cs, res) ) { printf("rnn_int_enc failed\n"); return 1; }
  const double t1 = wall();
  long diff = 0;
  std::vector<long> dl(tr.lanes, 0);
  pool.Run(tr.lanes, [&](int b, int) {
    int hs[RNN_MAXH], lg[256];
    uint fr[256];
    I.Start(hs);
    int s = na;
    for( size_t i = size_t(b)*cs; i<std::min<size_t>(n, size_t(b+1)*cs); i++ ) {
      I.Step(hs, s, lg);
      const uint tot = RnnFreqs(lg, na, fr);
      const int k = tr.seqidx[i];
      uint lo = 0;
      for( int j = 0; j<k; j++ ) lo += fr[j];
      if( res[i*3]!=lo || res[i*3+1]!=fr[k] || res[i*3+2]!=tot ) dl[b]++;
      s = k;
    }
  });
  const double t2 = wall();
  for( long x : dl ) diff += x;
  printf("  rnn_int_enc: %ld of %u codes differ (device %.2fs, host %.2fs)\n", diff, n, t1-t0, t2-t1);
  if( diff ) bad++;
  std::unique_ptr<RnnClInt> ic(RnnMakeIntDev(I, n, cs));
  std::vector<int> prev(tr.lanes, na);
  std::vector<uint> fq(size_t(tr.lanes)*na);
  std::vector<std::vector<int>> hs(tr.lanes, std::vector<int>(I.c.h));
  for( auto& h : hs ) I.Start(h.data());
  long sdiff = 0;
  const int steps = std::min<uint>(cs, 300);
  for( int t = 0; t<steps; t++ ) {
    if( !ic->Step(prev.data(), t==0, fq.data()) ) { printf("rnn_int_step failed\n"); return 1; }
    for( int b = 0; b<tr.lanes; b++ ) {
      int lg[256];
      uint fr[256];
      I.Step(hs[b].data(), prev[b], lg);
      RnnFreqs(lg, na, fr);
      if( memcmp(fr, &fq[size_t(b)*na], na*4) ) sdiff++;
      const size_t i = size_t(b)*cs+t;
      prev[b] = i<n ? tr.seqidx[i] : 0;
    }
  }
  printf("  rnn_int_step: %ld of %d lane steps differ\n", sdiff, steps*tr.lanes);
  if( sdiff ) bad++;
  D.Report(stdout);
  printf("%s (training gradient: worst rel. error %.2e)\n", bad ? "FAILED" : "ok", worst);
  g_ocl = 0;
  return bad ? 1 : 0;
}
#else
int main() { printf("built without OpenCL headers\n"); return 1; }
#endif
