// Finds a Warp: where B is bent against what was made of A.  For jpegdiff c, so with
// floating point; the result is rounded.
//
// It takes two grey images, of the prediction and of B, and moves points of the first
// so that it looks like the second: by least squares, from how much each pixel is off
// and how steep it is there.  Each point is also held to the mean of those around it,
// more so where there is little to see.  First few points and blurred images, then
// more points and sharp ones.

struct Bender {
  uint  w,h;                            // of the images
  float *a,*b;                          // the prediction, and B
  double unit;                          // so many pixels of B are one here
  uint  x0,y0,x1,y1;                    // the part that there is something of A in
  float *pa,*pb,*q; int blur;           // both blurred so much; the first one bent
  double left;                          // how bad it is: the mean log2 of what is left, squared
  float wt[257][4];                     // Catmull-Rom

  // Both images are owned from here on
  void init( float* _a, float* _b, uint _w, uint _h, double _unit, const int* dst ) {
    uint i; a=_a; b=_b; w=_w; h=_h; unit=_unit; pa = pb = 0; blur = -1; left = 0;
    x0 = uint( ceil( dst[0]/unit ) )+1; y0 = uint( ceil( dst[1]/unit ) )+1; x1 = uint( dst[2]/unit ); y1 = uint( dst[3]/unit );
    x1 = x1>w ? w-1 : x1 ? x1-1 : 0; y1 = y1>h ? h-1 : y1 ? y1-1 : 0;
    q = (float*)malloc( size_t(w)*h*sizeof(float) ); if( q==0 ) out_of_memory();
    for( i=0; i<=256; i++ ) { const double z = i/256.0; wt[i][0] = float( z*(-0.5+z*(1-0.5*z)) ); wt[i][1] = float( 1+z*z*(-2.5+1.5*z) ); wt[i][2] = float( z*(0.5+z*(2-1.5*z)) ); wt[i][3] = float( z*z*(-0.5+0.5*z) ); }
  }
  void done( void ) { free(a); free(b); free(pa); free(pb); free(q); }
  uint small( void ) const { return (x1<x0+8) || (y1<y0+8); }

  // The mean of 2r+1 pixels, twice in each direction
  float* blurred( const float* p, uint r ) const {
    const size_t n = size_t(w)*h; float *o = (float*)malloc( n*sizeof(float) ), *t = (float*)malloc( n*sizeof(float) ); uint x,y,k; int j; const float m = 1.0f/float(2*r+1);
    if( !o || !t ) out_of_memory();
    memcpy( o, p, n*sizeof(float) );
    if( r ) for( k=0; k<2; k++ ) {
      for( y=0; y<h; y++ ) {
        const float* s = o+size_t(y)*w; float* d = t+size_t(y)*w; double c=0; for( j=-int(r); j<=int(r); j++ ) c += s[j<0 ? 0 : j>=int(w) ? w-1 : j];
        for( x=0; x<w; x++ ) { d[x] = float(c)*m; c += s[x+r+1<w ? x+r+1 : w-1]-s[x>r ? x-r : 0]; }
      }
      double* c = (double*)calloc( w, sizeof(double) ); if( c==0 ) out_of_memory();
      #define LINE(j) (t+size_t(j)*w)
      for( j=-int(r); j<=int(r); j++ ) { const float* s = LINE( j<0 ? 0 : j>=int(h) ? h-1 : j ); for( x=0; x<w; x++ ) c[x] += s[x]; }
      for( y=0; y<h; y++ ) {
        float* d = o+size_t(y)*w; const float *s = LINE( y+r+1<h ? y+r+1 : h-1 ), *e = LINE( y>r ? y-r : 0 );
        for( x=0; x<w; x++ ) { d[x] = float(c[x])*m; c[x] += s[x]-e[x]; }
      }
      #undef LINE
      free(c);
    }
    free(t);
    return o;
  }
  // Field v (nx*ny points, step pixels of B apart) in between, for a row of pixels: in pixels here
  void row_of( const double* v, uint nx, uint ny, double step, uint y, float* u, float* z ) const {
    const double k = unit/step, f = (y+0.5)*k; uint j = uint(f), i,x; if( j>ny-2 ) j = ny-2;
    const double t = f-j; const double *p = v+size_t(j)*nx, *r = p+size_t(nx)*ny;
    for( x=0; x<w; x++ ) {
      const double g = (x+0.5)*k; i = uint(g); if( i>nx-2 ) i = nx-2; const double s = g-i;
      u[x] = float( ((p[i]*(1-s)+p[i+1]*s)*(1-t)+(p[i+nx]*(1-s)+p[i+nx+1]*s)*t)/unit );
      z[x] = float( ((r[i]*(1-s)+r[i+1]*s)*(1-t)+(r[i+nx]*(1-s)+r[i+nx+1]*s)*t)/unit );
    }
  }
  void bend( const double* v, uint nx, uint ny, double step ) {
    uint x,y,j; float *u = (float*)malloc( size_t(w)*2*sizeof(float) ), *z = u+w; if( u==0 ) out_of_memory();
    const float lx = float(x0-1), ly = float(y0-1), hx = float(x1), hy = float(y1);        // (there is nothing beyond)
    for( y=y0-1; y<=y1; y++ ) {
      row_of( v, nx, ny, step, y, u, z ); float* o = q+size_t(y)*w;
      for( x=x0-1; x<=x1; x++ ) {
        float X = x+u[x], Y = y+z[x]; X = X<lx ? lx : X>hx ? hx : X; Y = Y<ly ? ly : Y>hy ? hy : Y;
        const int i = int(X), k = int(Y); const float *f = wt[int( (X-i)*256+0.5f )], *g = wt[int( (Y-k)*256+0.5f )]; float s = 0;
        if( (i>=1) && (k>=1) && (i+2<int(w)) && (k+2<int(h)) ) {
          const float* r = pa+size_t(k-1)*w+i-1;
          for( j=0; j<4; j++,r+=w ) s += g[j]*(f[0]*r[0]+f[1]*r[1]+f[2]*r[2]+f[3]*r[3]);
        } else s = pa[size_t(k)*w+i];
        o[x] = s;
      }
    }
    free(u);
  }

  // Makes v better by up to n steps, with images blurred by r.  sigma: how much points
  // are likely to differ from the mean of their neighbours.  Returns by how much the
  // last step still changed them.
  double refine( double* v, uint nx, uint ny, double step, uint r, uint n, double sigma ) {
    const size_t np = size_t(nx)*ny; uint x,y,s; size_t i; double most=0; const double kk = unit/step;
    if( blur!=int(r) ) { free(pa); free(pb); pa = blurred( a, r ); pb = blurred( b, r ); blur = int(r); }
    double *H = (double*)malloc( np*7*sizeof(double) ), *o = H+np*5; if( H==0 ) out_of_memory();
    while( n-- ) {
      bend( v, nx, ny, step );
      double c=0,su=0,sv=0,suu=0,suv=0;                      // how bright and with what contrast
      for( y=y0; y<y1; y++ ) { const float *p = q+size_t(y)*w, *t = pb+size_t(y)*w; float a0=0,a1=0,a2=0,a3=0; for( x=x0; x<x1; x++ ) { a0 += p[x]; a1 += t[x]; a2 += p[x]*p[x]; a3 += p[x]*t[x]; } c += x1-x0; su += a0; sv += a1; suu += a2; suv += a3; }
      const double gain = (suv*c-su*sv)/(suu*c-su*su+1), off = (sv-gain*su)/c;
      if( !(gain>0.05) ) break;
      memset( H, 0, np*5*sizeof(double) ); double se=0,sl=0;
      for( y=y0; y<y1; y++ ) {
        const float *p = q+size_t(y)*w, *t = pb+size_t(y)*w; const double f = (y+0.5)*kk; uint j = uint(f); if( j>ny-2 ) j = ny-2; const double z = f-j;
        double *h0 = H+size_t(j)*nx*5, *h1 = h0+size_t(nx)*5;
        for( x=x0; x<x1; x++ ) {
          const double e = t[x]-gain*p[x]-off, ee = e*e, gx = gain*(p[x+1]-p[x-1])*0.5/unit, gy = gain*(p[x+w]-p[int(x)-int(w)])*0.5/unit, m = 1/(1+ee/400);
          const double g = (x+0.5)*kk; uint l = uint(g); if( l>nx-2 ) l = nx-2; const double s = g-l;
          const double c0 = gx*gx*m, c1 = gx*gy*m, c2 = gy*gy*m, c3 = gx*e*m, c4 = gy*e*m;
          #define ADD(h,w) { const double W = w; double* d = h; d[0] += W*c0; d[1] += W*c1; d[2] += W*c2; d[3] += W*c3; d[4] += W*c4; }
          ADD( h0+l*5, (1-s)*(1-z) ) ADD( h0+l*5+5, s*(1-z) ) ADD( h1+l*5, (1-s)*z ) ADD( h1+l*5+5, s*z )
          #undef ADD
          se += ee*m; sl += log2( ee+4 );
        }
      }
      left = sl/c;
      const double lam = se/c*(r*2+1)/(sigma*sigma);
      memcpy( o, v, np*2*sizeof(double) );
      for( s=0; s<30; s++ ) for( i=0; i<np; i++ ) {          // the least of |H*(v-o)-e|^2+lam*|v-m|^2, point by point
        const uint X = uint(i%nx), Y = uint(i/nx); double mx=0,my=0,m=0;
        #define NEXT(f,d) if( f ) { mx += v[sqword(i)+(d)]; my += v[sqword(i)+(d)+sqword(np)]; m++; }
        NEXT( X, -1 ) NEXT( X+1<nx, 1 ) NEXT( Y, -int(nx) ) NEXT( Y+1<ny, int(nx) )
        #undef NEXT
        const double* d = H+i*5; mx /= m; my /= m;
        const double A = d[0]+lam, B = d[1], C = d[2]+lam, E = d[3]+d[0]*o[i]+d[1]*o[i+np]+lam*mx, F = d[4]+d[1]*o[i]+d[2]*o[i+np]+lam*my, D = A*C-B*B;
        if( !(D>0) ) continue;
        v[i] = (E*C-B*F)/D; v[i+np] = (A*F-B*E)/D;
      }
      const double far = (r+1.5)*unit;                       // not farther than can be seen
      for( most=0,i=0; i<np*2; i++ ) { double d = v[i]-o[i]; d = d>far ? far : d<-far ? -far : d; v[i] = o[i]+d; if( fabs( d )>most ) most = fabs( d ); }
      if( most<0.02 ) break;
    }
    free(H);
    return most;
  }
  // Field v at more points, or fewer
  static double* resampled( const double* v, uint nx, uint ny, double step, uint mx, uint my, double to ) {
    const size_t np = size_t(nx)*ny, mp = size_t(mx)*my; double* o = (double*)malloc( mp*2*sizeof(double) ); uint x,y,a; if( o==0 ) out_of_memory();
    for( y=0; y<my; y++ ) for( x=0; x<mx; x++ ) {
      double f = x*to/step, g = y*to/step; if( f>nx-1.0 ) f = nx-1.0; if( g>ny-1.0 ) g = ny-1.0;
      const uint i = f<nx-2 ? uint(f) : nx-2, j = g<ny-2 ? uint(g) : ny-2; f -= i; g -= j;
      for( a=0; a<2; a++ ) { const double* p = v+a*np+size_t(j)*nx+i; o[a*mp+size_t(y)*mx+x] = (p[0]*(1-f)+p[1]*f)*(1-g)+(p[nx]*(1-f)+p[nx+1]*f)*g; }
    }
    return o;
  }
  static void rounded( const double* v, Warp& W ) {
    size_t i; const size_t n = size_t(W.n())*2;
    for( i=0; i<n; i++ ) { const double z = floor( v[i]*(1<<WVB)+0.5 ); W.v[i] = z<-WV_MAX ? -WV_MAX : z>WV_MAX ? int(WV_MAX) : int(z); }
  }
};
