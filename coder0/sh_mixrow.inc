// -------------------------------------------------------------
// sh_mixrow.inc -- MRF (068r2g): one Kalman filter across a row of M0 cells.
//
// The mixer EKF (sh_mix2.inc, EKF) learns theta = (W, b, gamma) per cell,
// covariance 3x3.  MRF groups the M0 cells into rows of R = 4 that differ
// in one context field only:
//   MRF 1: c1>>6, the coarsest field (rows: c2, node)
//   MRF 2: c2 bits 5..6, the ASCII case and letter bits (rows: the other
//          c2 bits, c1>>6, node): 'E' 'e' '%' ^E share a row
// and learns the row's 12 parameters with one covariance.  The prior is
// exchangeable across the row, P0 = diag(P0_W, P0_b, P0_g) (x) C,
// C = (1-rho_k) I + rho_k 11' per parameter type k (MRRW, MRRB, MRRG):
// one cell's evidence moves the others by the learned covariance.  The
// event is the cell's own (J on its 3 entries, h, e, the pseudo-observations
// b = 0, gamma = 0, noise q on its own diagonal, capped at P0), exactly the
// per-cell filter's math: rho = 0 reproduces it.  Each cell still predicts
// from its own theta; the row couples only the learning.
//
// A row is one 384 B record: the packed upper triangle of P (78 floats)
// and its cells' theta and age; the M0 table is not read while MRF holds
// the cells, and the next bit's two candidate rows are prefetched.  The
// event and the pseudo-observations update P in one pass (each scalar
// update reads its column of the updated P as P*e_i minus the pending
// rank-1 terms): ~1300 instructions per coded bit.  Default from 2g to 2l: MRF 1,
// R2-RESULTS.md sec.0g; off since 2m (XRMC, sec.0m), back with -DMRF=1 -DXRMC=0.  The sequential form reproduced the per-cell filter
// bit for bit at rho = 0; the one-pass form differs by rounding (1 B).
// 2l: on RowFilter / PackedKF (sh_rowfilter.inc), same streams.
// -------------------------------------------------------------

struct M0RowT {   // RowFilter traits: member = cell, entries (W, b, gamma)
  enum { R = 4, MMAX = 3*R, PER_ENTRY = 0, CLAMP_S = 0 };
  static int NE() { return 3; }
  static float p0( int k )  { return k==0 ? CP_M0::EKP0W : k==1 ? CP_M0::EKP0B : CP_M0::EKP0G; }
  static float rho( int k ) { return float( k==0 ? M0_MRRW : k==1 ? M0_MRRB : M0_MRRG ) / 256.0f; }
  static float qn( int k )  { return k==0 ? CP_M0::EKQW : k==1 ? CP_M0::EKQB : CP_M0::EKQG; }
  static float th0( int k ) { return k==0 ? CP_M0::WX0 : 0.0f; }
  static float lo( int k )  { return -hi(k); }
  static float hi( int k )  { return k==0 ? CP_M0::Wclip : k==1 ? CP_M0::Bclip : CP_M0::GB; }
};

struct alignas(64) MixRowKF : RowFilter<M0RowT> {
  uint age[R];        // the cells' event counts (saturating)

  void Prefetch() const { for( int i=0; i<int(sizeof(MixRowKF)); i+=64 ) __builtin_prefetch( (const char*)this + i, 1 ); }
  void Init() { RowFilter<M0RowT>::Init(); for( int a=0; a<R; a++ ) age[a] = 0; }

  // M0_MakeCx's cell index -> (row, the cell's place a in it)
  static uint RowOf( uint mx, int& a ) {
    const uint n = mx % 255, f = mx / 255, c2 = f >> 2, a1 = f & 3;
    if( MRF == 2 ) {
      a = int( (c2 >> 5) & 3 );
      const uint c2r = (c2 & 0x1F) | ((c2 >> 2) & 0x20);
      return (c2r*4 + a1)*255 + n;
    }
    a = int(a1);
    return c2*255 + n;
  }

  // the cell a as a Mix2_Cell for Mix() (EKM 0: Mix reads only W, b, gamma)
  Mix2_Cell Cell( int a ) const {
    Mix2_Cell c; c.w.val = th[a*3]; c.b.val = th[a*3+1];
#if MIXG
    c.gm.val = th[a*3+2];
#endif
    c.age = age[a];
    return c;
  }

  // cell c's (W, b, gamma) += d*sc, boxed (gamma only under MIXG&1)
  void PutCell( int c, const float* d, float sc ) {
    float* t = th + c*3;
    t[0] = clamp( t[0] + d[0] * sc, -CP_M0::Wclip, CP_M0::Wclip );
    t[1] = clamp( t[1] + d[1] * sc, -CP_M0::Bclip, CP_M0::Bclip );
#if MIXG&1
    t[2] = clamp( t[2] + d[2] * sc, -CP_M0::GB, CP_M0::GB );
#endif
  }

  // the event on cell a, then the pseudo-observations b = 0, W = WX0, gamma = 0
  // on it, with one downdate of P for all of them
  void Update( int a, int bit, const Mix2_Cell::Pred& pr, float ef, float hf ) {
    const int m = M();
    if( age[a] != ~0u ) age[a]++;
    // the cell filter's quantities (sh_mix2.inc Update, EKF path)
    const float p_o  = bit ? pr.p : (1.0f - pr.p);
    const float e_o  = (bit ? -1.0f : 1.0f) * p_o;
    const float ee   = (1.0f - CP_M0::E2E) * e_o - CP_M0::E2E * ef;   // the descent error, -dL/dz
    const float hown = pr.p * (1.0f - pr.p);
    const float diff = pr.s1 - pr.s2, w_1 = pr.wv * (1.0f - pr.wv);
    const float J[3] = { pr.G * diff * w_1 * pr.m, pr.m, (MIXG&1) ? pr.G * pr.zw * pr.m : 0.0f };
    const int o = a*3, c[3] = { o, o+1, o+2 };
    // noise on the cell's own diagonal, capped at the prior (it only grows: P stays PSD)
    NoiseMin( a, 1.0f );
    // the event: g = P J, theta += kappa*e*g/(1 + h*s); P -= h*g*g'/(1 + h*s) is
    // deferred: the pseudo-observations below read their columns of the
    // updated P as P*e_i minus the pending terms, and one pass applies all
    float u[3][MMAX], wgt[3]; int nu = 0;
    float* g = u[0];
    kf.template Gain<false>( m, 0, m, 3, c, J, g );
    const float s = PackedKF<MMAX>::Quad( 3, c, J, g );
    float h = hown;
    if( ECM && hf >= 0.0f ) h = hown + (ECL >= 0.0f ? ECL : CP_M0::E2E) * (hf - hown);
    h *= EKH;
    const float k  = 1.0f / (1.0f + h * s);
    const float ek = CP_M0::EKS * ee * k;
    wgt[0] = h * k; nu = 1;
    for( int r=0; r<R; r++ ) PutCell( r, g + r*3, ek );
    // pseudo-observations on the cell's own b, W, gamma (scalar updates in sequence)
    auto pobs = [&]( int kx, float th0, float lam ) {
      const int ii = o + kx;
      float* cv = u[nu];
      kf.Column( m, ii, cv );
      for( int i=0; i<m; i++ ) {
        float v = cv[i];
        for( int n=0; n<nu; n++ ) v -= wgt[n] * u[n][i] * u[n][ii];
        cv[i] = v;
      }
      const float kk = 1.0f / (cv[ii] + 1.0f / lam), bv = (th[ii] - th0) * kk;
      for( int r=0; r<R; r++ ) PutCell( r, cv + r*3, -bv );
      wgt[nu++] = kk;
    };
    if( CP_M0::EKBP != 0.0f ) pobs( 1, 0.0f, CP_M0::EKBP );
    if( CP_M0::EKWP != 0.0f ) pobs( 0, CP_M0::WX0, CP_M0::EKWP );
#if MIXG&1
    if( CP_M0::EKGP != 0.0f ) pobs( 2, 0.0f, CP_M0::EKGP );
#endif
    kf.DowndateSqrt( m, nu, u, wgt );
  }
};
