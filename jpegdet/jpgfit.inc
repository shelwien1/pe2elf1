// Finds a Map: where each column and row of B was taken from in A, and by what
// filter.  For jpegdiff c, so with floating point; the result is rounded.
//
// The scaling is separable.  Given the rows, each column is a combination of A's
// columns near to where it is, so its place is where that fits best, and the filter
// is a matter of least squares.  Then the same for the rows, and again, with a
// narrower filter each time, as places are known better.
//
// There are many ways to make a thumbnail, and this knows them by their places:
//   - each at the same distance from the last: any scaler, whatever its filter;
//   - on a grid, evenly but for rounding: the nearest pixels of A, or of an image of
//     some other size that A or the thumbnail was made by way of;
//   - on a grid, with steps that have to be told one by one: cameras that do so for
//     each tile, or twice;
//   - anywhere.
// Places on a grid cost less to tell, and are more exact than what can be measured
// of one column.  Finder tries them all.
//
// Where the image has much detail more is left over, but it does not take that many
// more bits, so that what counts there is weighted down.

struct Fit {
  enum { LINES = 240 };                 // so many of the other direction are looked at
  enum { NP = 2 };
  Plane a[NP],b[NP]; uint np;           // planes of A, turned, and what they became in B (not owned)
  uint  N[2],n[2];                      // their sizes
  Vec<uint> L[2];                       // for columns, which rows; for rows, which columns; of each plane

  struct Axis {                         // what is known of an axis
    double *p;                          // places, in pixels of A
    int    *at;                         // on the grid
    double pitch,from;                  // the grid
    uint   line;                        // at[i]==i
    uint   even; double num,phase;      // at[i]==floor(i*num+phase)+first
    int    first;
    double s, k[KN];                    // the filter
  } X[2];
  double *info[2];                      // how well each place is known
  // For each x of axis i what L[i] have there, W[i] floats, of which those beyond L[i].n are 0
  uint   W[2];
  float  *R[2]; double least;           // 1/(mean square of what is left+least) in the block that x,L[i][l] is in
  float  *Y[2];                         // b there
  float  *T[2];                         // a there, scaled in the other direction: N[i] of them
  double *was[2];                       // and by what: the places, distance and filter of the other axis
  float  *E; int* c0; uint C;           // place(): the squares for each place and grid point from c0 on, C of them

  void init( const Plane* _a, const Plane* _b, uint _np ) {
    uint i,j,m;
    np=_np; for( i=0; i<np; i++ ) { a[i]=_a[i]; b[i]=_b[i]; }
    N[0]=a[0].w; N[1]=a[0].h; n[0]=b[0].w; n[1]=b[0].h; least = 64; bzero( X ); E = 0; c0 = 0; C = 0;
    for( i=0; i<2; i++ ) {
      m = n[1-i]; L[i].init();
      uint z = m<LINES ? m : uint(LINES); for( j=0; j<z*np; j++ ) L[i].add( uint( (qword(j%z)*2+1)*m/(z*2) ) );
      z *= np;
      X[i].p = (double*)calloc( n[i], sizeof(double) ); X[i].at = (int*)calloc( n[i], sizeof(int) ); info[i] = (double*)calloc( n[i], sizeof(double) );
      W[i] = up8( z );
      T[i] = (float*)calloc( size_t(W[i])*N[i], sizeof(float) ); R[i] = (float*)calloc( size_t(W[i])*n[i], sizeof(float) ); Y[i] = (float*)calloc( size_t(W[i])*n[i], sizeof(float) );
      was[i] = (double*)calloc( m+1+KN, sizeof(double) );                                       // (there is no distance of 0)
      if( !X[i].p || !X[i].at || !info[i] || !T[i] || !R[i] || !Y[i] || !was[i] ) out_of_memory();
      for( j=0; j<n[i]; j++ ) { float *r = R[i]+size_t(j)*W[i], *y = Y[i]+size_t(j)*W[i]; for( m=0; m<z; m++ ) { r[m] = 0.01f; y[m] = float( target( i, m, j ) ); } }
    }
  }
  void done( void ) { uint i; free(E); free(c0); for( i=0; i<2; i++ ) { L[i].done(); free( X[i].p ); free( X[i].at ); free( info[i] ); free( T[i] ); free( R[i] ); free( Y[i] ); free( was[i] ); } }

  static double tri( const double* k, double t ) {           // t in knots
    t += KH+1; if( (t<=0) || (t>=KN+1) ) return 0;
    const int i = int(t); const double z = t-i;
    return (i>0 ? k[i-1]*(1-z) : 0)+(i<KN ? k[i]*z : 0);
  }
  // The weights for place p of axis i, from pixel f on; how many.
  uint weights( uint i, double p, int& f, float* w ) const {
    const Axis& x = X[i]; const double sup = (KH+1)*x.s; int j,e; double sum=0; uint m;
    f = int( ceil( p-sup ) ); e = int( floor( p+sup ) )+1; const int f0 = f<0 ? 0 : f>=int(N[i]) ? int(N[i])-1 : f; int last = f0;
    memset( w, 0, size_t(e-f+1)*sizeof(float) );
    for( j=f; j<e; j++ ) {
      const double v = tri( x.k, (j-p)/x.s ); const int q = j<f0 ? f0 : j>=int(N[i]) ? int(N[i])-1 : j;
      w[q-f0] += float(v); sum += v; if( q>last ) last = q;
    }
    f = f0; m = uint(last-f0)+1;
    if( sum<=1e-6 ) { memset( w, 0, m*sizeof(float) ); w[0] = 1; return m; }
    for( j=0; j<int(m); j++ ) w[j] = float( w[j]/sum );
    return m;
  }
  uint most_weights( void ) const { return up8( uint( (KH+1)*2*(X[0].s>X[1].s ? X[0].s : X[1].s) )+4 ); }
  float* buffer( uint k=1 ) const { float* w = (float*)malloc( size_t(most_weights())*k*sizeof(float) ); if( w==0 ) out_of_memory(); return w; }

  // A scaled along the other axis than i.
  void side( uint i ) {
    const Axis& o1 = X[1-i]; const uint n1 = n[1-i]; double* z = was[i];
    if( (z[n1]==o1.s) && (memcmp( z, o1.p, n1*sizeof(double) )==0) && (memcmp( z+n1+1, o1.k, sizeof(o1.k) )==0) ) return;
    memcpy( z, o1.p, n1*sizeof(double) ); z[n1] = o1.s; memcpy( z+n1+1, o1.k, sizeof(o1.k) );
    uint l,j,m,x; int f; const uint nl = uint(L[i].n), w1 = W[i], most = most_weights();
    float *w = buffer( nl ), *t = 0; uint* at = (uint*)malloc( size_t(nl)*2*sizeof(uint) ); if( at==0 ) out_of_memory();
    for( l=0; l<nl; l++ ) {                                  // what each line is made of
      float* v = w+size_t(l)*most; m = weights( 1-i, o1.p[L[i].p[l]], f, v ); at[l*2] = uint(f); at[l*2+1] = m;
      for( ; m&7; m++ ) v[m] = 0;
    }
    if( i==0 ) {
      enum { PART = 64 };                                    // so many pixels of all lines at a time
      t = (float*)malloc( size_t(PART)*8*sizeof(float) ); if( t==0 ) out_of_memory();
      for( x=0; x<N[0]; x+=PART ) {
        const uint k = N[0]-x<PART ? N[0]-x : uint(PART);
        for( l=0; l<nl; l+=8 ) {
          for( j=0; j<8; j++ ) {
            if( l+j>=nl ) { memset( t+j*PART, 0, PART*sizeof(float) ); continue; }
            const Plane& A = plane( a, 0, l+j ); combine( t+j*PART, A.row(at[(l+j)*2])+x, A.w, w+size_t(l+j)*most, at[(l+j)*2+1], up8( k ) );
          }
          to_columns( T[0]+size_t(x)*w1+l, w1, t, PART, k );
        }
      }
    } else for( x=0; x<N[1]; x++ ) {
      float* s = T[1]+size_t(x)*w1; const byte* o[NP]; for( j=0; j<np; j++ ) o[j] = a[j].row(x);
      for( l=0; l<nl; l++ ) s[l] = dot( w+size_t(l)*most, o[l*np/nl]+at[l*2], up8( at[l*2+1] ) );
    }
    free(w); free(at); free(t);
  }
  const Plane& plane( const Plane* p, uint i, uint l ) const { return p[l*np/uint(L[i].n)]; }
  double target( uint i, uint l, uint x ) const { const uint y = L[i].p[l]; const Plane& B = plane( b, i, l ); return i ? B.row(x)[y] : B.row(y)[x]; }

  // The filter of axis i for its places; side( i ) is there.
  enum { M = KN+1 };
  double G[M][M+1];                     // least squares
  void filter( uint i ) { memset( G, 0, sizeof(G) ); normal( i ); solve( X[i].k ); }
  // The same one for both: the average of what is best for each, given the other
  void filter_both( void ) {
    uint i; for( i=0; i<2; i++ ) side( i );
    memset( G, 0, sizeof(G) ); for( i=0; i<2; i++ ) normal( i );
    solve( X[0].k ); memcpy( X[1].k, X[0].k, sizeof(X[1].k) ); X[1].s = X[0].s;
  }
  void normal( uint i ) {
    enum { PART = 128, PAIRS = M*(M+1)/2+M };                 // so many lines at a time, which fit into the L1 cache with all M+1 rows
    Axis& X_ = X[i]; uint x,j,k,l,m; int q; const double s = X_.s; const uint w1 = W[i];
    const int sup = int( ceil( (KH+1)*s ) ), taps = 2*sup+2; double old[KN], norm;
    memcpy( old, X_.k, sizeof(old) );
    // For each point of it, which pixels it is for and how much
    const uint most = 2*uint( ceil( s ) )+3; uint cnt[KN];
    const float** tp = (const float**)malloc( size_t(KN)*most*sizeof(float*) ); float *tw = (float*)malloc( (size_t(KN)*most+w1)*sizeof(float) ), *sw = tw+size_t(KN)*most;
    static float F[(M+1)*PART], Z[PAIRS*8]; static double S[PAIRS*8];                 // what each point gives, 1, and what there is; and their products
    if( !tp || !tw ) out_of_memory();
    memset( S, 0, sizeof(S) );
    const uint every = (n[i]+319)/320;                       // enough for so few unknowns
    for( x=every/2; x<n[i]; x+=every ) {
      const double p = X_.p[x]; const int f = int( floor(p) )-sup;
      for( norm=0,q=0; q<taps; q++ ) norm += tri( old, (f+q-p)/s );
      norm = norm>1e-6 ? 1/norm : 1;
      memset( cnt, 0, sizeof(cnt) );
      for( q=0; q<taps; q++ ) {
        const double g = (f+q-p)/s+KH; const int e = int( floor(g) );       // it is between these two
        const float *t = T[i]+size_t(f+q<0 ? 0 : f+q>=int(N[i]) ? int(N[i])-1 : f+q)*w1;
        for( k=0; k<2; k++ ) {
          const int z = e+int(k); if( (z<0) || (z>=KN) || (cnt[z]>=most) ) continue;
          const size_t o = size_t(z)*most+cnt[z]++; tp[o] = t; tw[o] = float( (k ? g-e : 1-g+e)*norm );
        }
      }
      roots( sw, R[i]+size_t(x)*w1, w1 );
      memset( Z, 0, sizeof(Z) );
      for( l=0; l<w1; l+=PART ) {
        const uint nl = w1-l<PART ? w1-l : uint(PART);
        for( k=0; k<KN; k++ ) combine( F+k*PART, tp+size_t(k)*most, l, tw+size_t(k)*most, cnt[k], sw+l, nl );
        for( j=0; j<nl; j++ ) F[KN*PART+j] = 30*sw[l+j];
        scale_to( F+M*PART, Y[i]+size_t(x)*w1+l, sw+l, nl );
        gram( F, PART, M+1, Z, nl );
      }
      add_lanes( S, Z, PAIRS*8 );
    }
    for( l=0,j=0; j<M; j++ ) for( k=j; k<=M; k++,l+=8 ) for( m=0; m<8; m++ ) G[j][k] += S[l+m];
    free(tp); free(tw);
  }
  void solve( double* r ) {
    uint j,k,m; double norm;
    for( norm=0,j=0; j<M; j++ ) { norm += G[j][j]; for( k=0; k<j; k++ ) G[j][k] = G[k][j]; }
    for( j=0; j<M; j++ ) G[j][j] += norm/M*1e-5;
    for( j=0; j<M; j++ ) {                                   // (positive definite)
      if( G[j][j]<=0 ) return;
      for( k=j+1; k<M; k++ ) { const double e = G[k][j]/G[j][j]; for( m=j; m<=M; m++ ) G[k][m] -= e*G[j][m]; }
    }
    for( j=M; j-->0; ) { for( k=j+1; k<M; k++ ) G[j][M] -= G[j][k]*G[k][M]; G[j][M] /= G[j][j]; }
    for( norm=0,j=0; j<KN; j++ ) norm += G[j][M];
    if( norm<=0 ) return;
    for( j=0; j<KN; j++ ) r[j] = G[j][M]/norm;
  }

  // The places of axis i, on the grid (pitch,from), not farther than win from where
  // they are.  Steps that are usual cost less.  Afterwards info[] and off[] tell
  // where they would be without a grid.
  double bits[2],left[2];               // that the steps take, and what is left does, about
  void place( uint i, double win, double* off ) {
    Axis& x = X[i]; int j,f,g0,g1; uint q,l,m,c; const uint nl = uint(L[i].n), w1 = W[i], nx = n[i];
    const int H = int( win/x.pitch+0.5 )>1 ? int( win/x.pitch+0.5 ) : 1;
    C = uint(2*H+1); free(E); free(c0);
    float* w = buffer(); c0 = (int*)malloc( nx*sizeof(int) );
    for( g0=1<<30,g1=-(1<<30),q=0; q<nx; q++ ) { c0[q] = int( floor( (x.p[q]-x.from)/x.pitch+0.5 ) )-H; if( c0[q]<g0 ) g0 = c0[q]; if( c0[q]+int(C)>g1 ) g1 = c0[q]+int(C); }
    E = (float*)malloc( size_t(nx)*C*sizeof(float) ); float *D = (float*)malloc( size_t(nx)*C*sizeof(float) ), *U = (float*)malloc( size_t(w1)*sizeof(float)*size_t(g1-g0) );
    short* from = (short*)malloc( size_t(nx)*C*sizeof(short) );
    if( !w || !c0 || !E || !D || !U || !from ) out_of_memory();
    for( j=g0; j<g1; j++ ) { m = weights( i, x.from+x.pitch*j, f, w ); combine( U+size_t(j-g0)*w1, T[i]+size_t(f)*w1, w1, w, m, w1 ); }
    for( q=0; q<nx; q++ ) distances( E+size_t(q)*C, U+size_t(c0[q]-g0)*w1, w1, C, Y[i]+size_t(q)*w1, R[i]+size_t(q)*w1, w1 );
    // What steps cost, by how they were
    enum { NS = 1024 }; static double h[NS]; double z=0; const double mid = double(x.at[nx-1]-x.at[0])/(nx-1);
    for( j=0; j<NS; j++ ) h[j] = 0.3*exp( -fabs( j-mid )*1.5 )+1e-4;
    for( q=1; q<nx; q++ ) { j = x.at[q]-x.at[q-1]; if( (j>=0) && (j<NS) ) h[j] += 1; }
    for( j=0; j<NS; j++ ) z += h[j];
    for( j=0; j<NS; j++ ) h[j] = -log2( h[j]/z );
    // How much of a square is a bit?  Not all of what is left is seen after B's quantisation.
    const double scale = double(n[1-i])*np/nl*0.5*1.44;
    for( c=0; c<C; c++ ) D[c] = float( E[c]*scale );
    double *hh = (double*)malloc( (size_t(C)*5+16)*sizeof(double) ), *dd = hh+size_t(C)*2+4, *bb = dd+C+4; int* bi = (int*)(bb+C+4); if( hh==0 ) out_of_memory();
    for( q=1; q<nx; q++ ) {
      for( l=0; l<C*2+4; l++ ) { j = c0[q]-c0[q-1]-int(C-1)+int(l); hh[l] = (j<0) || (j>=NS) ? 1e30 : h[j]; }
      for( c=0; c<C; c++ ) dd[c] = D[size_t(q-1)*C+c];
      least_step( bb, bi, dd, hh, C );
      for( c=0; c<C; c++ ) { from[size_t(q)*C+c] = short(bi[c]); D[size_t(q)*C+c] = float( bb[c]+E[size_t(q)*C+c]*scale ); }
    }
    for( c=0,l=1; l<C; l++ ) if( D[size_t(nx-1)*C+l]<D[size_t(nx-1)*C+c] ) c = l;
    for( q=nx; q-->0; ) {
      const float* e = E+size_t(q)*C; x.at[q] = c0[q]+int(c); x.p[q] = x.from+x.pitch*x.at[q];
      const uint k = c<1 ? 1 : c>C-2 ? C-2 : c; const double cu = double(e[k-1])+e[k+1]-2*double(e[k]);
      double o = cu>0 ? (double(e[k-1])-e[k+1])/(2*cu)+int(k)-int(c) : 0; if( fabs(o)>1 ) o = o<0 ? -1 : 1;
      info[i][q] = cu>0 ? cu/(x.pitch*x.pitch) : 0; if( off ) off[q] = o*x.pitch;
      if( q ) c = uint( from[size_t(q)*C+c] );
    }
    for( bits[i]=0,q=1; q<nx; q++ ) { j = x.at[q]-x.at[q-1]; bits[i] += (j>=0) && (j<NS) ? h[j] : 12; }
    free(w); free(hh); free(D); free(U); free(from);
    x.line = x.even = 0;
  }

  // After place(): the even steps that fit best.  Of the squares, not of the places,
  // as many of these may not be known well.
  void evenly( uint i ) {
    Axis& x = X[i]; const uint nx = n[i]; uint q,g=0; int j,ph,o; double s=0,t=0,best=1e300; const double mid = (nx-1)*0.5; int bf=0; double bn=1,bp=0;
    for( q=0; q<nx; q++ ) { s += (q-mid)*x.at[q]; t += (q-mid)*(q-mid); }
    s = t>0 ? s/t : 1; t = 0; for( q=0; q<nx; q++ ) t += x.at[q]-s*(q-mid);
    const double m = t/nx+0.5;                               // where the middle one is, so that the mean of the fraction is lost
    const double du = 0.5/nx;
    for( g=0; g<2; g++ ) {
      const double n0 = g ? bn : s, p0 = g ? bf+bp+bn*mid : m;
      for( j=-10; j<=10; j++ ) for( ph=-16; ph<=16; ph++ ) {
        const double nn = n0+j*du*(g ? 0.1 : 1), c = p0+ph/(g ? 256.0 : 16.0)-nn*mid;     // floor( nn*q+c )
        double e = 0;
        for( q=0; (q<nx) && ((q&15) || (e<best)); q++ ) { o = int( floor( nn*q+c ) )-c0[q]; e += E[size_t(q)*C+uint( o<0 ? 0 : o>=int(C) ? int(C)-1 : o )]; }
        if( e<best ) { best = e; bn = nn; bf = int( floor( c ) ); bp = c-bf; }
      }
    }
    // As it will be coded
    x.num = floor( bn*65536+0.5 ); x.phase = floor( bp*256+0.5 ); if( x.phase>255 ) x.phase = 255; x.first = bf; x.even = 1; x.line = 0;
    for( q=0; q<nx; q++ ) { x.at[q] = bf+int( floor( (x.num*q+x.phase*256)/65536 ) ); x.p[q] = x.from+x.pitch*x.at[q]; }
    bits[i] = 48;
  }

  // The most likely grids that p is on, coarser than lo and not than hi: where the
  // sum of the unit vectors at angles p/pitch is long.
  uint grids( uint i, const double* p, double lo, double hi, double* pitch, uint most ) const {
    uint q,l,k,m,c=0; const double span = fabs( p[n[i]-1]-p[0] )+1, df = 0.2/span, f0 = 1/hi; double mw=0;
    m = uint( (1/lo-f0)/df )+1; if( m>60000 ) m = 60000;
    const uint nx = (n[i]+3)&~3u;
    double *r = (double*)calloc( m+nx*5, sizeof(double) ), *w = r+m, *cr = w+nx, *ci = cr+nx, *dr = ci+nx, *di = dr+nx; if( r==0 ) out_of_memory();
    for( q=0; q<n[i]; q++ ) mw += info[i][q];
    mw = mw/n[i]+1e-9;
    for( q=0; q<n[i]; q++ ) w[q] = info[i][q]>mw ? 1 : info[i][q]/mw;
    const double tau = 2*3.14159265358979;
    for( q=0; q<n[i]; q++ ) { cr[q] = w[q]*cos( tau*f0*p[q] ); ci[q] = w[q]*sin( tau*f0*p[q] ); dr[q] = cos( tau*df*p[q] ); di[q] = sin( tau*df*p[q] ); }
    for( l=0; l<m; l++ ) r[l] = turn_all( cr, ci, dr, di, nx );
    for( ; c<most; c++ ) {
      for( k=0,l=1; l<m; l++ ) if( r[l]>r[k] ) k = l;
      if( r[k]<=0 ) break;
      pitch[c] = 1/(f0+k*df);
      for( l=k>8 ? k-8 : 0; (l<=k+8) && (l<m); l++ ) r[l] = 0;
    }
    free(r);
    return c;
  }
  // Those of a pitch: the phase, and the nearest points.
  void on_grid( uint i, double pitch, const double* p ) {
    Axis& x = X[i]; double re=0,im=0; uint q; const double f = 2*3.14159265358979/pitch;
    for( q=0; q<n[i]; q++ ) { re += info[i][q]*cos( f*p[q] ); im += info[i][q]*sin( f*p[q] ); }
    x.pitch = pitch; x.from = atan2( im, re )/f; x.line = x.even = 0;
    for( q=0; q<n[i]; q++ ) { x.at[q] = int( floor( (p[q]-x.from)/pitch+0.5 ) ); x.p[q] = x.from+pitch*x.at[q]; }
  }
  void keep( uint i, Axis& y, double& bi, double& ss ) const {
    const Axis& x = X[i]; double* p = y.p; int* at = y.at; bi = bits[i]; ss = left[i];
    if( p==0 ) { p = (double*)malloc( n[i]*sizeof(double) ); at = (int*)malloc( n[i]*sizeof(int) ); if( !p || !at ) out_of_memory(); }
    memcpy( p, x.p, n[i]*sizeof(double) ); memcpy( at, x.at, n[i]*sizeof(int) );
    y = x; y.p = p; y.at = at;
  }
  void take( uint i, const Axis& y ) { Axis& x = X[i]; double* p = x.p; int* at = x.at; memcpy( p, y.p, n[i]*sizeof(double) ); memcpy( at, y.at, n[i]*sizeof(int) ); x = y; x.p = p; x.at = at; }
  // What is left for the places as they are, by blocks of 8x8: about how many bits
  // that takes; and if f_set how much that is, for next time.
  void measure( uint i, uint f_set=0 ) {
    uint l,q,m,z; int f; double s=0; const uint nl = uint(L[i].n), w1 = W[i], nx = n[i];
    const uint bh = 8*((n[1-i]+LINES*8-1)/(LINES*8)), nb = (nx+7)/8, mb = (n[1-i]+bh-1)/bh*np;       // blocks, in the direction of x and in the other
    float *w = buffer(), *t = (float*)malloc( size_t(w1)*2*sizeof(float) ); uint* at = (uint*)(t+w1);        // t: what is left; at: the row of blocks
    double* e = (double*)calloc( size_t(nb)*mb*2, sizeof(double) ); if( !e || !t ) out_of_memory();
    for( l=0; l<nl; l++ ) at[l] = L[i].p[l]/bh+l*np/nl*(mb/np);
    #define BLOCK(l) (size_t(at[l])*nb)
    for( q=0; q<nx; q++ ) {
      m = weights( i, X[i].p[q], f, w );
      const float* y = Y[i]+size_t(q)*w1; combine( t, T[i]+size_t(f)*w1, w1, w, m, w1 );
      for( l=0; l<nl; l++ ) { const float v = t[l]-y[l]; const size_t o = (BLOCK(l)+q/8)*2; e[o] += v*v; e[o+1]++; }
    }
    for( z=0; z<nb*mb; z++ ) if( e[z*2+1]>0 ) { s += e[z*2+1]*log2( e[z*2]/e[z*2+1]+least ); e[z*2] = 1/(e[z*2]/e[z*2+1]+least); }
    if( f_set ) for( q=0; q<nx; q++ ) for( l=0; l<nl; l++ ) R[i][size_t(q)*w1+l] = float( e[(BLOCK(l)+q/8)*2] );
    #undef BLOCK
    left[i] = (s-log2( least )*nl*nx)*0.5*double(n[1-i])*np/nl; free(w); free(t); free(e);
  }

  // The line at*pitch+from that is nearest to p.
  void straight( uint i, const double* p ) {
    Axis& x = X[i]; double sw=0,sx=0,sy=0,xx=0,xy=0,w,mw=0,d; uint q;
    for( q=0; q<n[i]; q++ ) mw += info[i][q];
    mw = mw/n[i]*2+1e-9;
    for( q=0; q<n[i]; q++ ) { w = info[i][q]; w = w>mw ? 1 : w/mw+1e-6; sw += w; sx += w*x.at[q]; sy += w*p[q]; }
    sx /= sw; sy /= sw;
    for( q=0; q<n[i]; q++ ) { w = info[i][q]; w = w>mw ? 1 : w/mw+1e-6; d = x.at[q]-sx; xx += w*d*d; xy += w*d*(p[q]-sy); }
    if( (xx<=0) || (xy<=0) ) return;
    x.pitch = xy/xx; x.from = sy-x.pitch*sx;
    for( q=0; q<n[i]; q++ ) x.p[q] = x.from+x.pitch*x.at[q];
  }
  void make_line( uint i, const double* p ) { uint q; for( q=0; q<n[i]; q++ ) X[i].at[q] = int(q); straight( i, p ); X[i].line = 1; X[i].even = 0; bits[i] = 0; }

  // As a Map; the filter of chroma is left as it is.
  void store( Map& M ) const {
    uint i,q;
    if( (M.n[0]!=n[0]) || (M.n[1]!=n[1]) ) M.size( n[0], n[1] );
    for( i=0; i<2; i++ ) {
      const Axis& x = X[i]; const int first = x.line ? 0 : x.at[0];
      M.line[i] = x.line; M.pitch[i] = int( floor( x.pitch*(1<<MPB)+0.5 ) ); M.from[i] = int( floor( (x.from+x.pitch*first)*(1<<MOB)+0.5 ) );
      for( q=0; q<n[i]; q++ ) M.at[i][q] = x.at[q]-first;
      M.even[i] = x.even; if( x.even ) { M.num[i] = uint( x.num ); M.phase[i] = uint( x.phase ); }
    }
    store_filter( M, 0 );
  }
  void store_filter( Map& M, uint chroma ) const {
    uint i,j; double m;
    for( i=0; i<2; i++ ) {
      const Axis& x = X[i];
      M.dist[chroma][i] = uint( x.s*(1<<KSB)+0.5 );
      for( m=0,j=0; j<KN; j++ ) if( fabs(x.k[j])>m ) m = fabs(x.k[j]);
      for( j=0; j<KN; j++ ) M.k[chroma][i][j] = int( floor( x.k[j]/m*quant+0.5 ) );
    }
  }
  static double quant;
};
double Fit::quant = 48;
