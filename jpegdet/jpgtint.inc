// Finds a Tint: what became of A's colours in B.  For jpegdiff c, so with floating point;
// the result is rounded.
//
// It has A's colours where B's pixels are, and finds what the points of the grid have to be
// for B's coefficients to come out: by least squares.  It is not known what these were
// before they were quantised, only from where to where: what is in there already counts as
// likely, given how far off the prediction is.  Each point is also held to what those that it
// is between lead to expect, as strongly as it takes bits to say that it is not that.

struct Tinter {
  const Frame *A,*B; Predictor* R; Pipe M;                   // M: what the Tint is for
  uint* id;                             // the last Pipe.tint_id used
  uint  n_at; uint* at;                 // MCU rows, R->band from each on
  byte* x[4]; size_t n;                 // A's colours there, in all of B's width
  Tint* T; double* d;                   // what the points should be, 4 for each
  // Most points are often not needed: these are numbers of those that are, nu if one is not.
  struct Held { uint at,by[4],k; };     // that one is between two or four others
  uint nu; uint *use,*near; Held* by;   // which they are; those next to them, 1<<ni for each; by has them few to many
  double *H,*lam;                       // how much each has to do with those next to it; how much each is held
  double* slow;                         // makes solve() slower to move what is hardly known: by how many are between it and others that are not needed
  static constexpr double HOLD = 4, OVER = 1.4, NOISE = 1;   // for what a bit is worth; how far a step goes; what is expected to be off, as a coefficient
  static constexpr double LEAST = 1e-3;                      // how much a point is held at least
  enum { PAST = 5 };
  double* past; uint n_past;            // the last steps, for each component: where they were from, how far they were to go

  // Colours are where C has them.  At most so many pixels are looked at.
  void init( const Frame* _A, const Frame* _B, Predictor* _R, const Pipe& _M, const Pipe& C, size_t most, uint* _id ) {
    uint i,j; Plane D[4],*P[4]; A=_A; B=_B; R=_R; M=_M; id=_id; M.tint = 0; M.tint_id = 0; T=0; H=0; d=0; lam=0; slow=0; past=0; n_past=0; nu=0; use=near=0; by=0;
    const uint all = cdiv( B->mcuy, R->band ), rows = R->band*B->maxv*8; n_at = uint( most/(size_t(B->w)*rows) )+1; if( n_at>all ) n_at = all;
    at = (uint*)malloc( n_at*sizeof(uint) ); n = size_t(B->w)*rows*n_at;
    for( i=0; i<4; i++ ) { x[i] = i<A->nc ? (byte*)malloc( n+1 ) : 0; if( (i<A->nc) && (x[i]==0) ) out_of_memory(); } if( at==0 ) out_of_memory();
    for( j=0; j<n_at; j++ ) {
      at[j] = n_at==all ? j*R->band : uint( qword(B->mcuy-R->band)*(j*2+1)/(n_at*2) );
      uint y0 = at[j]*B->maxv*8, y1 = y0+rows; if( y1>B->h ) y1 = B->h;
      R->colours( C, y0, y1, P, D );
      for( i=0; i<A->nc; i++ ) { memcpy( x[i]+size_t(rows)*j*B->w, P[i]->row(y0), size_t(y1-y0)*B->w ); D[i].done(); }
    }
  }
  void done( void ) { uint i; for( i=0; i<4; i++ ) free(x[i]); free(at); free(H); free(d); free(lam); free(slow); free(past); free(use); free(near); free(by); H = d = lam = slow = past = 0; use = near = 0; by = 0; }

  // A pixel of B in one of A's colours: rows j of what is looked at, y of those
  template<class F> void each( F f ) const {
    const uint rows = R->band*B->maxv*8; uint j,y;
    for( j=0; j<n_at; j++ ) for( y=0; y<rows; y++ ) {
      const uint z = at[j]*B->maxv*8+y; if( (z<uint(M.dst[1])) || (z>=uint(M.dst[3])) ) continue;
      const byte* p[4]; for( uint i=0; i<4; i++ ) p[i] = x[i] ? x[i]+(size_t(j)*rows+y)*B->w : 0;
      f( j, y, p );
    }
  }
  template<uint N> void sums( double* o ) {
    const Tint& t = *T; const uint x0 = uint(M.dst[0]), x1 = uint(M.dst[2]);
    each( [&]( uint, uint, const byte* const* p ) {
      uint k[4],a[5],i,j,m,s; float w[5];
      for( uint x=x0; x<x1; x++ ) {
        for( s=0,i=0; i<N; i++ ) { const Tint::In& z = t.in[i][p[i][x]]; s += z.at; k[i] = z.key; }
        if( N==3 ) { t.order( k[0], k[1] ); t.order( k[1], k[2] ); t.order( k[0], k[1] ); }
        if( N==4 ) { t.order( k[0], k[1] ); t.order( k[2], k[3] ); t.order( k[0], k[2] ); t.order( k[1], k[3] ); t.order( k[1], k[2] ); }
        a[0] = s; w[0] = 1-float(k[0]>>16)/(1<<TNW);
        for( i=0; i<N; i++ ) { s += k[i]&0x3FFF; a[i+1] = s; w[i+1] = float((k[i]>>16)-(i+1<N ? k[i+1]>>16 : 0))/(1<<TNW); }
        for( i=0; i<=N; i++ ) { double* q = o+(size_t(a[i])<<N); for( q[0]+=w[i]*w[i],m=0,j=i; j<N; j++ ) { m |= 1u<<((k[j]>>14)&3); q[m] += w[i]*w[j+1]; } }
      }
    } );
  }
  // Which points are needed, and H of them; h is that for all
  void needed( const double* h ) {
    const Tint& t = *T; const uint N = 1u<<t.ni; uint i,k,m,s[16]; for( m=0; m<N; m++ ) for( s[m]=0,i=0; i<t.ni; i++ ) if( (m>>i)&1 ) s[m] += t.step[i];
    free(H); free(lam); free(slow); free(use); free(near); free(by); for( nu=0,i=0; i<t.size; i++ ) nu += t.u[i]>0;
    uint* num = (uint*)malloc( t.size*sizeof(uint) ); use = (uint*)malloc( (size_t(nu)+1)*sizeof(uint) ); near = (uint*)malloc( (size_t(nu)+1)*N*sizeof(uint) );
    by = (Held*)malloc( (size_t(nu)+1)*sizeof(Held) ); H = (double*)calloc( (size_t(nu)+1)*N, sizeof(double) ); lam = (double*)calloc( size_t(nu)+1, sizeof(double) ); slow = (double*)calloc( size_t(nu)+1, sizeof(double) );
    if( !num || !use || !near || !by || !H || !lam || !slow ) out_of_memory();
    for( k=0,i=0; i<t.size; i++ ) if( t.u[i] ) { use[k] = i; num[i] = k++; } else num[i] = nu;
    for( k=0; k<nu; k++ ) for( m=0; m<N; m++ ) { const double e = h[size_t(use[k])*N+m]; H[size_t(k)*N+m] = e; near[size_t(k)*N+m] = e!=0 ? num[use[k]+s[m]] : nu; }
    for( k=0,i=0; i<t.size; i++ ) {
      const Tint::Point& p = t.pt[i]; const uint a = p.at, b = p.d; if( t.u[a]==0 ) { if( b ) { const double e = LEAST*(p.four ? 81.0/256 : 0.25); slow[num[a-b]] += e; slow[num[a+b]] += e; } continue; }
      Held& e = by[k++]; e.at = num[a]; e.k = b==0 ? 0 : p.four ? 4 : 2; for( m=0; m<4; m++ ) e.by[m] = nu;
      if( b ) { e.by[0] = num[a-b]; e.by[1] = num[a+b]; if( p.four ) { e.by[2] = num[a-3*b]; e.by[3] = num[a+3*b]; } }
    }
    free(num);
  }
  // What those that one is between lead to expect of it; one number for each point
  static double middle( const double* v, const Held& p ) {
    return p.k==4 ? (9*(v[p.by[0]]+v[p.by[1]])-v[p.by[2]]-v[p.by[3]])/16 : (v[p.by[0]]+v[p.by[1]])/2;
  }
  // Adds to y what holds points that are v
  void held( const double* v, double* y ) const {
    for( uint i=0; i<nu; i++ ) {
      const Held& p = by[i]; const uint a = p.at; double e = v[a]; if( p.k ) e -= middle( v, p ); e *= lam[a]; y[a] += e; if( p.k==0 ) continue;
      if( p.k==4 ) { y[p.by[0]] -= e*9/16; y[p.by[1]] -= e*9/16; y[p.by[2]] += e/16; y[p.by[3]] += e/16; } else { y[p.by[0]] -= e/2; y[p.by[1]] -= e/2; }
    }
  }
  // y = what the pixels and that ask of points that are v
  void times( const double* v, double* y ) const {
    const uint N = 1u<<T->ni; uint i,m; memset( y, 0, (size_t(nu)+1)*sizeof(double) );
    for( i=0; i<nu; i++ ) {
      const double* q = H+size_t(i)*N; const uint* s = near+size_t(i)*N; if( q[0]==0 ) continue;
      const double z = v[i]; double e = q[0]*z; for( m=1; m<N; m++ ) if( q[m]!=0 ) { e += q[m]*v[s[m]]; y[s[m]] += q[m]*z; } y[i] += e;
    }
    held( v, y ); y[nu] = 0;
  }
  // Adds to v what makes that g: conjugate gradients
  void solve( double* v, const double* g, uint most ) const {
    const uint n = nu, N = 1u<<T->ni; uint i,k; double *r = (double*)calloc( (size_t(n)+1)*5, sizeof(double) ), *z = r+n+1, *p = z+n+1, *q = p+n+1, *c = q+n+1; if( r==0 ) out_of_memory();
    for( i=0; i<n; i++ ) c[i] = H[size_t(i)*N]+lam[i]+slow[i]+1e-9;
    for( i=0; i<n; i++ ) { const Held& a = by[i]; if( a.k ) { const double e = lam[a.at]*(a.k==4 ? 81.0/256 : 0.25); c[a.by[0]] += e; c[a.by[1]] += e; } }
    double rz=0,rz0; for( i=0; i<n; i++ ) { r[i] = g[i]; z[i] = r[i]/c[i]; p[i] = z[i]; rz += r[i]*z[i]; } rz0 = rz;
    for( k=0; (k<most) && (rz>rz0*1e-7) && (rz>1e-9); k++ ) {
      times( p, q ); double a=0; for( i=0; i<n; i++ ) a += p[i]*q[i]; if( a<=0 ) break; a = rz/a;
      double s=0; for( i=0; i<n; i++ ) { v[i] += a*p[i]; r[i] -= a*q[i]; z[i] = r[i]/c[i]; s += r[i]*z[i]; }
      const double b = s/rz; rz = s; for( i=0; i<n; i++ ) p[i] = z[i]+b*p[i];
    }
    free(r);
  }

  // T as d has it, not rounded to what is coded, but to 1/64
  void put( void ) { for( size_t i=0; i<size_t(T->size)*4; i++ ) { const double e = floor( d[i]+0.5 ); T->v[i] = short( e<-TN_MAX ? -TN_MAX : e>TN_MAX ? TN_MAX : e ); } }

  // Where a coefficient was in the step that it was rounded to, given that it should be e steps
  // from the middle, but for some noise s: how far from there.
  static double cdf( double x ) { return 0.5*erfc( -x/sqrt(2.0) ); }
  static double inside( double e, double s ) {               // e: middle less what is predicted
    const double a = (e-0.5)/s, b = (e+0.5)/s; if( a>5 ) return e-0.5+s/a; if( b<-5 ) return e+0.5+s/b;
    const double p = cdf( b )-cdf( a ); if( p<1e-12 ) return a>0 ? e-0.5 : e+0.5;
    return s*0.3989422804*(exp( -a*a/2 )-exp( -b*b/2 ))/p;
  }
  enum { NE = 64, ME = 6 };             // for so many steps of 1/NE
  // What B's pixels should be more than what is predicted, for the component; f_all: as if it
  // was known what they were.  o has rows of w, for all that is looked at.  Returns how much
  // that is, squared.
  double wanted( uint i, uint j, float* o, uint w, uint f_all ) const {
    static float in[64][NE*ME+2];
    static float cs[8][8]; static uint f_cs=0; uint x,y,k,u,v; const Comp& C = B->c[i]; double s=0;
    if( f_cs==0 ) { for( x=0; x<8; x++ ) for( u=0; u<8; u++ ) cs[x][u] = float( cos( (2*x+1)*u*3.14159265358979323846/16 )*(u ? 0.5 : sqrt(0.125)) ); f_cs = 1; }
    if( !f_all ) for( k=0; k<64; k++ ) for( u=0; u<NE*ME+2; u++ ) in[k][u] = float( inside( double(u)/NE, NOISE/(C.q[k] ? C.q[k] : 1) ) );
    for( y=0; y<R->band*C.v; y++ ) for( x=0; x<C.bw; x++ ) {
      float t[64],a[64]; float* q = o+size_t(y)*8*w+x*8; const uint yy = y+at[j]*C.v; uint any=0;
      if( (yy>=C.h8) || (x>=C.w8) ) { for( v=0; v<8; v++ ) memset( q+v*w, 0, 8*sizeof(float) ); continue; }
      const int* r = R->block( i, x, yy ); const short* b = C.p+(size_t(yy)*C.bw+x)*64;
      for( k=0; k<64; k++ ) {
        float e = float(b[k])-float(r[k])*(1.0f/PF1);
        if( !f_all ) { if( C.q[k]==0 ) e = 0; else { const float m = fabsf( e )*NE; float g; if( m>=NE*ME ) g = m/NE-0.5f; else { const uint l = uint(m); g = in[k][l]+(in[k][l+1]-in[k][l])*(m-l); } e = e<0 ? -g : g; } }
        t[k] = e*C.q[k]; any |= e!=0;
      }
      if( any==0 ) { for( v=0; v<8; v++ ) memset( q+v*w, 0, 8*sizeof(float) ); continue; }
      for( k=0; k<64; k++ ) s += double(t[k])*t[k];
      for( v=0; v<8; v++ ) for( k=0; k<8; k++ ) { float e=0; for( u=0; u<8; u++ ) e += cs[k][u]*t[v*8+u]; a[v*8+k] = e; }
      for( k=0; k<8; k++ ) { float e[8] = { 0 }; for( v=0; v<8; v++ ) { const float z = cs[k][v]; for( u=0; u<8; u++ ) e[u] += z*a[v*8+u]; } memcpy( q+k*w, e, sizeof(e) ); }
    }
    return s;
  }
  // From d by v, or rather to where this and the steps before it lead, if it goes on like that:
  // Anderson's way.
  void go( uint c, const double* v ) {
    const uint n = nu, K = 1u<<T->ni, m = n_past<PAST ? n_past : uint(PAST); uint i,j,k; double a[PAST][PAST+1],g[PAST];
    #define X(k) (past+(size_t(c)*(PAST+1)*2+((k)%(PAST+1))*2)*n)
    double *x = X(n_past), *f = x+n; for( i=0; i<n; i++ ) { x[i] = d[size_t(use[i])*4+c]; f[i] = v[i]; }
    for( j=0; j<m; j++ ) for( k=0; k<=m; k++ ) {
      const double *p = X(n_past-j)+n, *q = X(n_past-j-1)+n, *r = X(n_past-k)+n, *s = X(n_past-k-1)+n; double e=0;
      if( k<m ) for( i=0; i<n; i++ ) e += (p[i]-q[i])*(r[i]-s[i])*H[size_t(i)*K]; else for( i=0; i<n; i++ ) e += (p[i]-q[i])*f[i]*H[size_t(i)*K];
      a[j][k] = e;
    }
    for( j=0; j<m; j++ ) a[j][j] *= 1+1e-6;
    for( j=0; j<m; j++ ) { const double e = a[j][j]; if( e<=0 ) { for( k=0; k<=m; k++ ) a[j][k] = 0; continue; } for( k=j; k<=m; k++ ) a[j][k] /= e; for( i=0; i<m; i++ ) if( i!=j ) { const double z = a[i][j]; for( k=j; k<=m; k++ ) a[i][k] -= z*a[j][k]; } }
    for( j=0; j<m; j++ ) g[j] = a[j][m];
    for( i=0; i<n; i++ ) {
      double e = x[i]+f[i]; for( j=0; j<m; j++ ) { const double *p = X(n_past-j), *q = X(n_past-j-1); e -= g[j]*(p[i]-q[i]+p[i+n]-q[i+n]); }
      d[size_t(use[i])*4+c] = e;
    }
    #undef X
  }
  // One step: from what T does now to what is closer to B.  f_all: the first one, for which what
  // was quantised is as good as known.
  double step( uint f_all ) {
    const uint nc = B->nc, x0 = uint(M.dst[0]), x1 = uint(M.dst[2]); uint i,j; double left=0; float* o[4]; Pipe N = M;
    N.tint = T; N.tint_id = ++*id;
    double* g = (double*)calloc( size_t(T->size)*4, sizeof(double) ); if( g==0 ) out_of_memory();
    for( i=0; i<nc; i++ ) { o[i] = (float*)malloc( size_t(B->c[i].bw)*8*B->c[i].v*8*R->band*sizeof(float) ); if( o[i]==0 ) out_of_memory(); }
    uint was = ~0u, *col[4];                                 // where in a component each column is
    for( i=0; i<nc; i++ ) { col[i] = (uint*)malloc( (size_t(B->w)+1)*sizeof(uint) ); if( col[i]==0 ) out_of_memory(); for( j=0; j<B->w; j++ ) col[i][j] = uint( qword(j)*B->c[i].h/B->maxh ); }
    each( [&]( uint j, uint y, const byte* const* p ) {
      uint i,k,x,a[5],w[5]; const float* q[4];
      if( j!=was ) { R->run( N, at[j], 15 ); for( i=0; i<nc; i++ ) left += wanted( i, j, o[i], B->c[i].bw*8, f_all ); was = j; }
      for( i=0; i<nc; i++ ) { const Comp& C = B->c[i]; q[i] = o[i]+size_t(y*C.v/B->maxv)*C.bw*8; }
      const uint N = T->ni;
      for( x=x0; x<x1; x++ ) {
        float e[4],s=0; for( i=0; i<nc; i++ ) { e[i] = q[i][col[i][x]]; s += fabsf( e[i] ); } if( s==0 ) continue;
        if( N==1 ) T->around<1>( p, x, a, w ); else if( N==3 ) T->around<3>( p, x, a, w ); else T->around<4>( p, x, a, w );
        for( k=0; k<=N; k++ ) { double* z = g+size_t(a[k])*4; const float f = float(w[k]); for( i=0; i<nc; i++ ) z[i] += f*e[i]; }
      }
    } );
    for( i=0; i<nc; i++ ) { free(o[i]); free(col[i]); }
    // Those that hold it are about how far it is from the usual now
    const uint n = nu; double* v = (double*)malloc( (size_t(n)+1)*3*sizeof(double) ), *t = v+n+1, *y = t+n+1; if( v==0 ) out_of_memory(); int us[4];
    for( i=0; i<nc; i++ ) {
      for( j=0; j<n; j++ ) { T->usual( use[j], B->f_ycck, us ); t[j] = d[size_t(use[j])*4+i]-us[i]; y[j] = 0; } t[n] = y[n] = 0;
      for( j=0; j<n; j++ ) {                                 // by what it takes to say that it is that far off
        const Held& p = by[j]; if( p.k==0 ) continue;
        const double e = fabs( t[p.at]-middle( t, p ) )/(1<<TNB), un = pow( 2, (18-nbits( T->u[use[p.at]] ))*0.5 )/(1<<TNB), z = HOLD/((e+un/4)*(e+un)+LEAST);
        lam[p.at] = z<50 ? z : 50;
      }
      held( t, y );
      for( j=0; j<n; j++ ) { y[j] = g[size_t(use[j])*4+i]*(f_all ? 1 : OVER)*(double(1<<TNB)/(1<<TNW))-y[j]; v[j] = 0; }
      solve( v, y, 200 );
      if( f_all ) for( j=0; j<n; j++ ) d[size_t(use[j])*4+i] += v[j]; else go( i, v );
    }
    if( !f_all ) n_past++;
    // (what is far beyond black and white is so by chance)
    for( j=0; j<T->size*4; j++ ) { const double least = -64*(1<<TNB), most = 319*(1<<TNB); d[j] = d[j]<least ? least : d[j]>most ? most : d[j]; }
    free(v); free(g); put();
    return left;
  }
  // Some of them, and back to the best if it got worse since: what does not show in B, as it was
  // quantised, can lead them away.  (Or for a while only: 2%.)  Returns what was left before the last.
  double steps( uint f_first ) {
    const size_t n = size_t(T->size)*4*sizeof(double); double left=0, least=1e300; double *was = (double*)malloc( n ), *best = (double*)malloc( n ); uint i; if( !was || !best ) out_of_memory();
    for( i=0; i<8; i++ ) {
      memcpy( was, d, n ); left = step( f_first && (i==0) );
      if( left<least ) { least = left; double* p = best; best = was; was = p; }
    }
    if( left>least*1.02 ) { memcpy( d, best, n ); put(); left = least; }
    free(was); free(best); return left;
  }
  // The next: with more points or as many, and what the last one, L, has there: l; or the first.
  Tint* next( const Tint* L, const double* l, uint lev, uint base ) {
    uint i,c; int us[4];
    T = (Tint*)malloc( sizeof(Tint) ); if( T==0 ) out_of_memory(); T->init(); T->make( A->nc, B->nc, lev ); T->base = base;
    Pipe N = M; N.tint = T; N.tint_id = 0; R->census( N, *T );
    double* was = d; d = (double*)calloc( size_t(T->size)*4, sizeof(double) ); if( d==0 ) out_of_memory();
    if( L ) {
      const uint more = lev-L->lev;
      double* e = (double*)calloc( size_t(T->size)*4, sizeof(double) ); if( e==0 ) out_of_memory();       // off the usual
      for( i=0; i<T->size; i++ ) {
        const Tint::Point& q = T->pt[i]; uint x[4],k,z=0,odd=0; T->usual( q.at, B->f_ycck, us );
        for( k=0; k<T->ni; k++ ) { x[k] = q.at/T->step[k]%((1u<<lev)+1); odd |= x[k]&((1u<<more)-1); z += (x[k]>>more)*L->step[k]; }
        for( c=0; c<B->nc; c++ ) e[size_t(q.at)*4+c] = odd==0 ? l[size_t(z)*4+c]-us[c] : Tint::between( e, q, c );
        for( c=0; c<B->nc; c++ ) d[size_t(q.at)*4+c] = us[c]+e[size_t(q.at)*4+c];
      }
      free(e);
    } else for( i=0; i<T->size; i++ ) { T->usual( i, B->f_ycck, us ); for( c=0; c<B->nc; c++ ) d[size_t(i)*4+c] = us[c]; }
    free(was); put();
    double* h = (double*)calloc( size_t(T->size)<<T->ni, sizeof(double) ); if( h==0 ) out_of_memory(); if( T->ni==1 ) sums<1>( h ); else if( T->ni==3 ) sums<3>( h ); else sums<4>( h );
    needed( h ); free(h); for( i=0; i<nu; i++ ) lam[i] = LEAST;        // (step() sets it for those between others)
    free(past); past = (double*)malloc( (size_t(nu)+1)*4*(PAST+1)*2*sizeof(double) ); if( past==0 ) out_of_memory(); n_past = 0;
    return T;
  }
};
