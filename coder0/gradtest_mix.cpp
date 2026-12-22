// gradtest_mix.cpp -- end-to-end gradient check of p = SSE( mix2(C0, C1) );
// built and run by gtm.sh (exact libm math: schrau_exact.inc).
//
//   gradtest_mix [file] [bytes]        (default: book1, 200000)
//
// Warms the tables on a prefix of the file through the components' own per-bit
// code (no couplers, no row filter: they move parameters, not gradients), and
// at every 97th bit compares, against central finite differences of the final
// loss L = -ln P(coded bit), P = sq(z_sse):
//   - the chain factors main() hands back through the stages: e_f*dzdz at
//     the mixer's output logit, e_f*dzdz*d1 and e_f*dzdz*d2 at the two
//     counters' logits;
//   - the SSE cells' end-to-end chain, e_f*sh0 and e_f*sh1 times dz/dy for
//     y = ln K of the two bracketing cells;
//   - the gradient each updater actually receives, Newton or Kalman (GRAD_HOOK
//     records gd = -dL/dtheta as the updater takes it): the mixer's W, b and
//     log gain, and mw and ln K of both counter cells.  That is the A2 blend,
//     (1-E2E)*dL_own/dtheta + E2E*dL/dtheta with L_own the component's own
//     -ln P, so the reference is the same blend of the two differences.  u/v
//     are not checked here: their gradient runs through the RTRL traces, a
//     derivative over the cell's history (gradtest.cpp checks those).
// Upstream checks use only bits whose mixed logit is inside the SSE's input
// range, away from its bucket knots (beyond +-LIM the final prediction does
// not depend on anything upstream and every chained gradient is 0, which
// the check would pass trivially), and whose counter logits are inside the
// mixer's input clip.  Relative errors of ~1e-4 median and <1% p99 are
// float/FD noise; the largest come from saturated cells (q0 = 1, gradients
// ~1e-4) where the loss difference is below float resolution.  Fails (exit 1)
// if a median is over 2e-3, a 99th percentile over 5e-2 or a sign is wrong.
#include <vector>
#include <algorithm>
static std::vector<float> hook;
void grad_test_hook( float gd, float, float ) { hook.push_back(gd); }
#define main coder_main
#include "coder0.cpp"
#undef main

// a copy of one SSE row (its NB cells), for the perturbed evaluations
struct Row {
  SSE_Cell c[SSE_NB_MAX];
  explicit Row( const SSE_Cell* p ) { for( int j=0; j<CP_S0::NB; j++ ) c[j] = p[j]; }
  SSE_Pred<CP_S0> Predict( float z ) const { return S0_SSE::Predict( c, z ); }
};
static double nll( double z, int bit ) { return log1p( exp( bit ? z : -z ) ); }
// the losses of the final prediction and of each component's own
struct Losses { double f, m, c0, c1; };
static Losses lossof( const C0_Cell& a, const C1_Cell& b, const Mix2_Cell& m, const Row& s, int bit ) {
  auto p0 = a.PredictF(); auto p1 = b.PredictF(); auto pm = m.Mix( p0.z, p1.z ); auto ps = s.Predict( pm.z );
  return Losses{ nll( ps.z, bit ), nll( pm.z, bit ), nll( p0.z, bit ), nll( p1.z, bit ) };
}
struct Stat { const char* name; std::vector<double> rel; int sign_bad = 0, n = 0; };
static void add( Stat& s, double ana, double num ) {
  double d = fabs(ana-num), sc = fmax(fabs(num), 1e-3);
  s.rel.push_back( d/sc ); s.n++;
  if( fabs(num) > 1e-3 && ana*num < 0 ) s.sign_bad++;
}
int main( int argc, char** argv ) {
  const char* name = argc>1 ? argv[1] : "book1";
  FILE* f = fopen(name,"rb"); if( !f ) { fprintf( stderr, "gradtest_mix: no file %s\n", name ); return 2; }
  std::vector<unsigned char> buf( argc>2 ? atoi(argv[2]) : 200000 );
  const size_t len = fread(buf.data(),1,buf.size(),f); fclose(f);
  C0.C0_Init(); for( uint i=0; i<uint(C0_Cx_Volume); i++ ) C0.C0_tbl[i].Init();
  C1.C1_Init(); for( uint i=0; i<uint(C1_Cx_Volume); i++ ) C1.C1_tbl[i].Init();
  M0.M0_Init(); for( uint i=0; i<uint(M0_Cx_Volume); i++ ) M0.M0_tbl[i].Init();
  S0.S0_Init(); for( uint i=0; i<uint(S0_Cx_Volume); i++ ) S0_SSE::Init( &S0.S0_tbl[ qword(i)*CP_S0::NB ] );
  Stat szm{"dL/dz_mix = e_f*dzdz"}, sz0{"dL/dz_C0 = e_m*d1"}, sz1{"dL/dz_C1 = e_m*d2"},
       ss0{"SSE cell j   ln K chain"}, ss1{"SSE cell j+1 ln K chain"}, sW{"mixer W"}, sB{"mixer b"}, sG{"mixer log gain"},
       s0m{"C0 mw"}, s0k{"C0 ln K"}, s1m{"C1 mw"}, s1k{"C1 ln K"};
  int last_c=0, c2=0; long nbit=0, nsamp=0, nin=0;
  const double h = 5e-3;
  const float LIM = CP_S0::LIM, knot = 2.0f*LIM/float(CP_S0::NB-1), zm = CP_M0::ZM, zx = CP_S0::ZMAX;
  const size_t muv0 = (CEKF&1) ? 0 : 2, muv1 = (CEKF&2) ? 0 : 2;   // the hook's records before mw: u and v's Newton steps come first, a Kalman step (mw, ln K) before them
  for( size_t pos=0; pos<len; pos++ ) {
    uint c = buf[pos];
    for( uint cxt=1; cxt<256; ) {
      int bit = (c>>7)&1;
      uint ox = C0_MakeCx(c2,last_c,cxt), oy = C1_MakeCx(c2,last_c,cxt), mx = M0_MakeCx(c2,last_c,cxt);
      SSE_Cell* sr = &S0.S0_tbl[ qword(S0_MakeCx(last_c,cxt))*CP_S0::NB ];
      C0_Cell& a = C0.C0_tbl[ox]; C1_Cell& b = C1.C1_tbl[oy]; Mix2_Cell& m = M0.M0_tbl[mx];
      auto pr0 = a.PredictF(); auto pr1 = b.PredictF(); auto pm = m.Mix( pr0.z, pr1.z ); auto ps = S0_SSE::Predict( sr, pm.z );
      float pf = sq( ps.z ), e_f = pf - float(1-bit), e_m = e_f * ps.dzdz;
      if( (++nbit % 97)==0 ) {
        nsamp++;
        const Row s( sr );
        // is the mixed logit inside the SSE's range, away from its knots?
        float xk = (pm.z + LIM) / knot, dk = fabsf( xk - roundf(xk) ) * knot;
        bool upstream = fabsf(pm.z) < LIM - 0.1f && dk > 0.1f;
        bool in0 = fabsf(pr0.z) < zm-0.05f, in1 = fabsf(pr1.z) < zm-0.05f;
        auto fd = [&](auto mutate) {
          C0_Cell A=a; C1_Cell B=b; Mix2_Cell M=m; Row R=s; mutate(A,B,M,R,+h); Losses p = lossof(A,B,M,R,bit);
          A=a; B=b; M=m; R=s;                               mutate(A,B,M,R,-h); Losses q = lossof(A,B,M,R,bit);
          return Losses{ (p.f-q.f)/(2*h), (p.m-q.m)/(2*h), (p.c0-q.c0)/(2*h), (p.c1-q.c1)/(2*h) }; };
        auto blend = []( double E, double own, double fin ) { return (1-E)*own + E*fin; };
        // the SSE cells: y = ln K of the two bracketing cells; dz_sse/dz_cell = sh, dz_cell/dy = z_cell
        if( dk > 0.02f && fabsf(ps.pr0.z) < zx-0.1f )
          add( ss0, e_f*ps.sh0*ps.pr0.z, fd([&](C0_Cell&,C1_Cell&,Mix2_Cell&,Row& R,double d){ R.c[ps.j].k_state.val += d; }).f );
        if( dk > 0.02f && fabsf(ps.pr1.z) < zx-0.1f )
          add( ss1, e_f*ps.sh1*ps.pr1.z, fd([&](C0_Cell&,C1_Cell&,Mix2_Cell&,Row& R,double d){ R.c[ps.j+1].k_state.val += d; }).f );
        if( upstream ) {
          nin++;
          auto Lzm = [&](float z){ return nll( s.Predict(z).z, bit ); };
          add( szm, e_m, (Lzm(pm.z+h)-Lzm(pm.z-h))/(2*h) );
          auto Lz = [&](float z0, float z1){ return nll( s.Predict( m.Mix(z0,z1).z ).z, bit ); };
          if( in0 ) add( sz0, e_m*pm.d1, (Lz(pr0.z+h,pr1.z)-Lz(pr0.z-h,pr1.z))/(2*h) );
          if( in1 ) add( sz1, e_m*pm.d2, (Lz(pr0.z,pr1.z+h)-Lz(pr0.z,pr1.z-h))/(2*h) );
          const Losses nW  = fd([](C0_Cell&,C1_Cell&,Mix2_Cell& M,Row&,double d){ M.w.val += d; });
          const Losses nB  = fd([](C0_Cell&,C1_Cell&,Mix2_Cell& M,Row&,double d){ M.b.val += d; });
#if MIXG&1
          const Losses nG  = fd([](C0_Cell&,C1_Cell&,Mix2_Cell& M,Row&,double d){ M.gm.val += d; });
#endif
          const Losses n0m = fd([](C0_Cell& A,C1_Cell&,Mix2_Cell&,Row&,double d){ A.mw_state.val += d; });
          const Losses n0k = fd([](C0_Cell& A,C1_Cell&,Mix2_Cell&,Row&,double d){ A.k_state.val  += d; });
          const Losses n1m = fd([](C0_Cell&,C1_Cell& B,Mix2_Cell&,Row&,double d){ B.mw_state.val += d; });
          const Losses n1k = fd([](C0_Cell&,C1_Cell& B,Mix2_Cell&,Row&,double d){ B.k_state.val  += d; });
          // the real updates, on copies, capturing each updater's gd = -dL/dtheta:
          // counter mw, ln K (a Newton step takes ln K only at |stP| >= stP_min); mixer [log gain], W, b
          const bool k0 = fabsf(pr0.stP) >= CP_C0::stP_min, k1 = fabsf(pr1.stP) >= CP_C1::stP_min;
          C0_Cell A=a; C1_Cell B=b; Mix2_Cell M=m;
          hook.clear(); A.C_Update( bit, pr0, 1.0f, e_m*pm.d1 ); const std::vector<float> h0 = hook;
          hook.clear(); B.C_Update( bit, pr1, 1.0f, e_m*pm.d2 ); const std::vector<float> h1 = hook;
          hook.clear(); M.Update( bit, pm, e_m );                 const std::vector<float> hm = hook;
          const size_t g = MIXG&1;
          if( h0.size() != 4u-((CEKF&1)==0 && !k0) || h1.size() != 4u-((CEKF&2)==0 && !k1) || hm.size() != 2+g )
            { printf( "gradtest_mix: unexpected updater calls: %zu %zu %zu\n", h0.size(), h1.size(), hm.size() ); return 1; }
          if( in0 ) { add( s0m, -h0[muv0], blend( CP_C0::E2E, n0m.c0, n0m.f ) ); if( k0 ) add( s0k, -h0[muv0+1], blend( CP_C0::E2E, n0k.c0, n0k.f ) ); }
          if( in1 ) { add( s1m, -h1[muv1], blend( CP_C1::E2E, n1m.c1, n1m.f ) ); if( k1 ) add( s1k, -h1[muv1+1], blend( CP_C1::E2E, n1k.c1, n1k.f ) ); }
          if( in0 && in1 ) {
            add( sW, -hm[g],   blend( CP_M0::E2E, nW.m, nW.f ) );
            add( sB, -hm[g+1], blend( CP_M0::E2E, nB.m, nB.f ) );
#if MIXG&1
            add( sG, -hm[0],   blend( CP_M0::E2E, nG.m, nG.f ) );
#endif
          }
        }
      }
      a.C_Update( bit, pr0, 1.0f, e_m*pm.d1 );
      b.C_Update( bit, pr1, 1.0f, e_m*pm.d2 );
      m.Update( bit, pm, e_m, pf*(1.0f-pf)*ps.dzdz*ps.dzdz );
      S0_SSE::Update( sr, bit, ps, e_f );
      c<<=1; cxt += cxt+bit;
    }
    c2 = last_c; last_c = buf[pos];
  }
  printf("%s, %zu bytes; E2E: C0 %.3f  C1 %.3f  M0 %.3f; Kalman updaters: M0 %i, counters (C0 1, C1 2) %i\n", name, len, CP_C0::E2E, CP_C1::E2E, CP_M0::E2E, EKF, CEKF);
  printf("%ld bits, %ld sampled, %ld with the mixed logit inside the SSE's range (upstream checks);\n", nbit, nsamp, nin);
  printf("relative error |analytic - FD| / max(|FD|, 1e-3):\n");
  printf("  %-24s %6s %10s %10s %10s %8s\n","quantity","n","median","p99","max","sign-");
  int bad = 0;
  for( Stat* st : { &szm,&sz0,&sz1,&ss0,&ss1,&sW,&sB,&sG,&s0m,&s0k,&s1m,&s1k } ) {
    auto r = st->rel; std::sort(r.begin(), r.end());
    if( r.empty() ) { printf("  %-24s none\n", st->name); continue; }
    const double md = r[r.size()/2], p99 = r[size_t(r.size()*0.99)];
    const bool ok = md < 2e-3 && p99 < 5e-2 && st->sign_bad == 0; bad += !ok;
    printf("  %-24s %6d %10.2e %10.2e %10.2e %8d %s\n", st->name, st->n, md, p99, r.back(), st->sign_bad, ok ? "ok" : "FAIL");
  }
  return bad != 0 || nin == 0;
}
