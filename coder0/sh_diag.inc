// -------------------------------------------------------------
// sh_diag.inc -- diagnostics printed to stderr at exit; the stream is unchanged.
//   -DCDIAG  counters: per table (C0 C1 S0) and age bucket (0, 1-3, 4-31, 32-1023,
//            1024+), the means of J^2 and |step| of u, v, mw logit, ln K, of
//            h = pK(1-pK) and of the event weight
//   -DMDIAG  mixer cells: the share of events at a box edge, the means and
//            histograms of W, b, gamma, and the ages
// -------------------------------------------------------------

#ifdef CDIAG
template<class CP> struct Counter;
struct CDiagAcc {
  double n[3][5], j2[3][5][4], st[3][5][4], h[3][5], gw[3][5];
  ~CDiagAcc() {
    const char* nm[3] = { "C0", "C1", "S0" };
    for( int b=0; b<3; b++ ) for( int a=0; a<5; a++ ) if( n[b][a] > 0 ) {
      double c = n[b][a];
      fprintf( stderr, "%s age%d n %.0f | J2 u %.3g v %.3g x %.3g y %.3g | step u %.3g v %.3g x %.3g y %.3g | h %.3g g %.3g\n", nm[b], a, c,
        j2[b][a][0]/c, j2[b][a][1]/c, j2[b][a][2]/c, j2[b][a][3]/c, st[b][a][0]/c, st[b][a][1]/c, st[b][a][2]/c, st[b][a][3]/c, h[b][a]/c, gw[b][a]/c );
    }
  }
};
static CDiagAcc cdiag;

// one C_Update: made before it steps, Add() after
template<class CP> struct CDiag {
  static constexpr int bi = std::is_same<CP,CP_C0>::value ? 0 : std::is_same<CP,CP_C1>::value ? 1 : std::is_same<CP,CP_S0>::value ? 2 : -1;
  int ab; float th[4];
  CDiag( const Counter<CP>& c ) {
    const uint age = c.age - 1;   // C_Update has counted the event
    ab = age==0 ? 0 : age<4 ? 1 : age<32 ? 2 : age<1024 ? 3 : 4; Get( c, th );
  }
  static void Get( const Counter<CP>& c, float* t ) { t[0] = c.wr0_state.val; t[1] = c.wr1_state.val; t[2] = c.mw_state.val; t[3] = c.k_state.val; }
  void Add( const Counter<CP>& c, float Ju, float Jv, float Jx, float Jy, float h, float g ) {
    if constexpr( bi >= 0 ) {
      const float J[4] = { Ju, Jv, Jx, Jy }; float t[4]; Get( c, t );
      cdiag.n[bi][ab] += 1; cdiag.h[bi][ab] += h; cdiag.gw[bi][ab] += g;
      for( int i=0; i<4; i++ ) { cdiag.j2[bi][ab][i] += J[i]*J[i]; cdiag.st[bi][ab][i] += fabsf(t[i]-th[i]); }
    }
  }
};
#endif

#ifdef MDIAG
template<class Cell> static void mdiag( const Cell* cells, uint num, const float (&box)[3] ) {
  static const char* nm[3] = { "W", "b", "g" };
  double nc=0, na=0, lo[3]={0}, hi[3]={0}, mean[3]={0};
  int hist[3][21]={{0}}, ha[12]={0};
  for( uint i=0; i<num; i++ ) {
    const Cell& m = cells[i]; if( m.age==0 ) continue;
    const double a = m.age; nc++; na += a;
    int lg = 0; while( lg<11 && (1u<<lg) <= m.age ) lg++; ha[lg]++;
    const float v[3] = { m.w.val, m.b.val, m.gm.val };
    for( int k=0; k<3; k++ ) {
      if( v[k] <= -box[k]*0.999f ) lo[k] += a;
      if( v[k] >=  box[k]*0.999f ) hi[k] += a;
      mean[k] += a*v[k]; hist[k][ int( (v[k]/box[k] + 1.0f)*10.0f + 0.5f ) ]++;
    }
  }
  fprintf( stderr, "mixer cells %.0f, events %.0f\n", nc, na );
  for( int k=0; k<3; k++ ) {
    fprintf( stderr, "%s: box %.3f, events at - %.3f, + %.3f, mean %.3f; cells by value:", nm[k], box[k], lo[k]/na, hi[k]/na, mean[k]/na );
    for( int j=0; j<21; j++ ) fprintf( stderr, " %d", hist[k][j] );
    fprintf( stderr, "\n" );
  }
  fprintf( stderr, "cells by log2(age):" ); for( int k=0; k<12; k++ ) fprintf( stderr, " %d", ha[k] ); fprintf( stderr, "\n" );
}
#endif
