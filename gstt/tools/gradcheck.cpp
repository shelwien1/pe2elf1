// gradcheck: the float backward pass against central differences, with the
// quantizers off (they have no derivative to check).  Several layouts:
// plain SBT, groups, order 3, non-square hidden layers, biases.
#include "../common.inc"
#include "../progress.inc"
#include "../vec.inc"
#include "../rc.inc"
#include "../net.inc"
#include "../train.inc"

static double LossOf(Model& M, Tape& T, const std::vector<float>& X, const int* tg) {
  M.Quantize();
  memcpy((void*)T.X(0), X.data(), X.size()*sizeof(float));
  Forward(M, T, 0);
  return LossGrad(M, T, tg, LANES, 1.0f/LANES);
}

int main() {
  const char* archs[] = {"2x2", "3x2:g4", "2x3:d4x8x8:g2", "3x2:d16x16:h8x32:b", "2x1:d256"};
  int bad = 0;
  for( const char* a : archs ) {
    NetCfg c;
    if( !ParseArch(a, c) ) { printf("parse %s failed\n", a); return 1; }
    Model M;
    if( !M.Build(c) ) { printf("build %s failed\n", a); return 1; }
    M.Init(7);
    M.quant = 0;
    Rng r(3);
    for( int l = 0; l<c.nl; l++ ) if( c.L[l].bias )
      for( int e = 0; e<c.L[l].outsz(); e++ ) M.w[M.off_b[l]+e] = 0.3f*(float)r.normal();
    Tape T;
    T.Init(M);
    std::vector<float> X(NIN*LANES);
    for( auto& x : X ) x = float(r.below(2));
    int tg[LANES];
    for( int j = 0; j<LANES; j++ ) tg[j] = r.below(256);
    LossOf(M, T, X, tg);
    T.grad.zero();
    Backward(M, T);
    std::vector<float> G(T.grad.data(), T.grad.data()+M.np);
    std::vector<double> errs;
    for( int it = 0; it<300; it++ ) {
      int i = r.below(M.nw);
      if( it%5==0 ) {   // biases too, where there are any
        int l = r.below(c.nl);
        if( c.L[l].bias ) i = M.off_b[l]+r.below(c.L[l].outsz());
      }
      const float w0 = M.w[i], h = 1e-3f;
      M.w[i] = w0+h; double lp = LossOf(M, T, X, tg);
      M.w[i] = w0-h; double lm = LossOf(M, T, X, tg);
      M.w[i] = w0;
      const double num = (lp-lm)/(2*h)/LANES, an = G[i];
      const double den = std::max(1e-4, fabs(num)+fabs(an));
      if( fabs(num)+fabs(an)<1e-6 ) continue;
      errs.push_back(fabs(num-an)/den);
    }
    // ReLU kinks crossed by the finite step make a few entries disagree, so
    // the test is on the median and on the share that agree within 5%
    std::sort(errs.begin(), errs.end());
    const double med = errs[errs.size()/2];
    const double ok5 = double(std::lower_bound(errs.begin(), errs.end(), 0.05)-errs.begin())/errs.size();
    const bool good = med<5e-3 && ok5>0.9;
    printf("%-22s %6d params, %3zu checked, median rel err %.1e, %.1f%% within 5%% %s\n", a,
           M.np, errs.size(), med, 100*ok5, good ? "ok" : "BAD");
    bad += !good;
  }
  return bad;
}
