// gradtest.cpp -- the derivatives inside Counter::C_Update against a double-
// precision reference; built and run by gt.sh.
//
// The counter's parameters are held fixed over a random history of bits and
// event weights (stepMax 0, no trace leaks), so the RTRL traces are the exact
// derivatives of the counts over that history, and the reference can compute
// them by central differences of the whole recursion.  Compared after each
// history:
//   - the traces, dn_i/dwr_j and d2n_i/dwr_j2;
//   - what the four ParamUpdaters receive (GRAD_HOOK): gr = -dL/dtheta and the
//     curvature term hc, where gr^2 - hc = d2L/dtheta2 for the mw logit and
//     ln K; u and v share one hc, the sum over ln wr0 and ln wr1.
// L = -ln P(coded bit) of the counter alone.  Fails (exit 1) if a median
// relative error is over 1e-3 or a 90th percentile over 2e-2.
#include <vector>
#include <algorithm>
struct Hook { float gd, gr, hc; };
static std::vector<Hook> hook;
void grad_test_hook( float gd, float gr, float hc ) { hook.push_back( Hook{ gd, gr, hc } ); }
#define main coder_main
#include "coder0.cpp"
#undef main

// C0's bundle with every step 0 and no leaks
template<class C> struct Frozen : C { static constexpr float stepMax = 0.0f; };
struct CPT : CP_C0 {
  typedef Frozen<CP_C0::Config_U>  Config_U;
  typedef Frozen<CP_C0::Config_V>  Config_V;
  typedef Frozen<CP_C0::Config_MW> Config_MW;
  typedef Frozen<CP_C0::Config_K>  Config_K;
  static constexpr float leakage1 = 1.0f, leakage2 = 1.0f;
};
typedef Counter<CPT> Cell;
static_assert( !CPT::KF && !CPT::KEXT, "gradtest: C0 on its Newton steps" );

struct Ev { int bit; double g; };
struct Ref { double n[2], z; };
static double dexp( double x ) { return exp( x ); }   // (expf is a macro; exp is not)
// the counts after the history and the logit they give; l0, l1 = ln wr0, ln wr1
static Ref run( const std::vector<Ev>& h, double l0, double l1, double x, double y ) {
  Ref r; r.n[0] = CPT::F0_P0; r.n[1] = CPT::F0_P1;
  if( r.n[0]+r.n[1]==0 ) r.n[0] = r.n[1] = iSCALE;
  const double w0 = dexp( l0 ), w1 = dexp( l1 );
  for( const Ev& e : h ) {
    r.n[e.bit]   = r.n[e.bit]  *(1 - w0*e.g) + e.g;
    r.n[e.bit^1] = r.n[e.bit^1]*(1 - w1*e.g);
  }
  const double mw = double(CPT::Config_MW::minVal) + double(CPT::MWspan)/(1 + dexp( -x ));
  const double q0 = r.n[0]/(r.n[0] + r.n[1] + 1e-8);
  const double p  = (q0*(1 - mw) + double(CPT::mwP0)*mw)*0.999998 + 0.000001;
  r.z = dexp( y )*log( p/(1 - p) );
  return r;
}
static double loss( double z, int bit ) { return log1p( dexp( bit ? z : -z ) ); }

struct Stat { const char* name; double floor; std::vector<double> rel; };
static void add( Stat& s, double ana, double num ) { s.rel.push_back( fabs( ana-num )/fmax( fabs( num ), s.floor ) ); }

int main() {
  Stat tw{"trace dn/dwr",1e-2}, tww{"trace d2n/dwr2",1}, gu{"u gradient",1e-3}, gv{"v gradient",1e-3}, huv{"u+v curvature",1e-3},
       gx{"mw gradient",1e-3}, hx{"mw curvature",1e-3}, gy{"ln K gradient",1e-3}, hy{"ln K curvature",1e-3};
  uint rnd = 12345; auto rn = [&]() { rnd = rnd*1664525u + 1013904223u; return (rnd >> 8)/double(1<<24); };
  for( int it=0; it<4000; it++ ) {
    // a random cell: parameters inside their boxes, a history of 2..64 events
    Cell c; c.Init();
    c.wr0_state.val = CPT::UVLO + float(0.2 + 0.6*rn())*(CPT::UVHI - CPT::UVLO);
    c.wr1_state.val = float(0.3*(2*rn() - 1))*CPT::UV_VH;
    c.mw_state.val  = float(-5 + 6*rn());
    c.k_state.val   = CPT::KYLO*0.5f*float(rn());
    // the history's pull on the parameters is 0 (Frozen), but the box clamp of (u+v, u-v) must not bind
    const float u = c.wr0_state.val, v = c.wr1_state.val;
    if( u+fabsf(v) >= CPT::UVHI || u-fabsf(v) <= CPT::UVLO ) continue;
    const double bias = rn(); std::vector<Ev> h( 2 + int(62*rn()) );
    for( Ev& e : h ) { e.bit = rn() < bias; e.g = float( rn() < 0.5 ? 1.0 : 0.05 + 0.95*rn() ); }
    for( const Ev& e : h ) c.C_Update( e.bit, c.PredictF(), float(e.g), 0.0f );
    const double l0 = double(u) + v, l1 = double(u) - v, x = c.mw_state.val, y = c.k_state.val;
    const Cell::Pred pr = c.PredictF();
    if( fabsf( pr.z ) > 6.0f || fabsf( pr.stP ) < CPT::stP_min ) continue;   // away from float saturation of 1-pK
    // the traces against central differences in wr
    const double w[2] = { dexp( l0 ), dexp( l1 ) };
    for( int j=0; j<2; j++ ) {
      const double d = 1e-4*w[j];
      const double lp = log( w[j]+d ), lm = log( w[j]-d );
      const Ref a = run( h, j ? l0 : lp, j ? lp : l1, x, y ), m = run( h, l0, l1, x, y ), b = run( h, j ? l0 : lm, j ? lm : l1, x, y );
      for( int i=0; i<2; i++ ) {
        add( tw,  c.rt.w[i][j],  (a.n[i] - b.n[i])/(2*d) );
        add( tww, c.rt.ww[i][j], (a.n[i] - 2*m.n[i] + b.n[i])/(d*d) );
      }
    }
    // the updaters' terms at one more event; E2E with ef = the own error: gd = gr
    const int bit = rn() < 0.5; const float ef = pr.pK - float(1-bit);
    hook.clear(); { Cell t = c; t.C_Update( bit, pr, 1.0f, ef ); }
    if( hook.size() != 4 ) { printf( "gradtest: %i updater calls, 4 expected\n", int(hook.size()) ); return 1; }
    auto L = [&]( double a, double b, double p, double q ) { return loss( run( h, a, b, p, q ).z, bit ); };
    const double L0 = L( l0, l1, x, y ), d = 1e-3;
    const double p0 = L(l0+d,l1,x,y), m0 = L(l0-d,l1,x,y), p1 = L(l0,l1+d,x,y), m1 = L(l0,l1-d,x,y),
                 px = L(l0,l1,x+d,y), mx = L(l0,l1,x-d,y), py = L(l0,l1,x,y+d), my = L(l0,l1,x,y-d);
    const double g0 = (p0-m0)/(2*d), g1 = (p1-m1)/(2*d), g2 = (px-mx)/(2*d), g3 = (py-my)/(2*d);
    add( gu, -hook[0].gr, g0 + g1 ); add( gv, -hook[1].gr, g0 - g1 );
    add( huv, hook[0].hc, g0*g0 + g1*g1 - (p0-2*L0+m0)/(d*d) - (p1-2*L0+m1)/(d*d) );
    add( gx, -hook[2].gr, g2 ); add( hx, hook[2].hc, g2*g2 - (px-2*L0+mx)/(d*d) );
    add( gy, -hook[3].gr, g3 ); add( hy, hook[3].hc, g3*g3 - (py-2*L0+my)/(d*d) );
    for( int k=0; k<4; k++ ) if( fabsf( hook[k].gd - hook[k].gr ) > 1e-5f*fabsf( hook[k].gr ) + 1e-9f ) { printf( "gradtest: gd != gr at ef = own error (%i)\n", k ); return 1; }
    if( hook[0].hc != hook[1].hc ) { printf( "gradtest: u and v curvature differ\n" ); return 1; }
  }
  printf( "Counter::C_Update against a double-precision reference, |error| / max(|ref|, floor):\n  %-16s %6s %10s %10s %10s\n", "term", "n", "median", "p90", "p99" );
  int bad = 0;
  for( Stat* s : { &tw, &tww, &gu, &gv, &huv, &gx, &hx, &gy, &hy } ) {
    std::vector<double>& r = s->rel; std::sort( r.begin(), r.end() );
    const double md = r[r.size()/2], p90 = r[size_t(r.size()*0.90)], p99 = r[size_t(r.size()*0.99)];
    const bool ok = md < 1e-3 && p90 < 2e-2; bad += !ok;
    printf( "  %-16s %6zu %10.2e %10.2e %10.2e %s\n", s->name, r.size(), md, p90, p99, ok ? "ok" : "FAIL" );
  }
  return bad != 0;
}
