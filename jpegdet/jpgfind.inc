// How was B made of A?  For jpegdiff, and only for the side that compresses, so
// that floating point is all right here: what comes out is a Pipe.
//
//  1. The turn, what part of A is what part of B, and whether one is not quite
//     upright, from small grey images.
//  2. The rest by trying: what gives the smallest result is right.
//  3. Whether colours are others, if that does not give it nearly exactly, see jpgtint.inc.
//  4. Whether it is bent, if so, see jpgwarp.inc.
//  5. Which parts of B are not from A, by what each takes to code.

struct Grey {                           // with sums, for the mean of any part
  uint w,h; double* s;
  void init( void ) { s=0; w=h=0; }
  void done( void ) { free(s); init(); }
  void make( const Plane& P ) {
    uint x,y; double a;
    w=P.w; h=P.h;
    s = (double*)calloc( size_t(w+1)*(h+1), sizeof(double) ); if( s==0 ) out_of_memory();
    for( y=0; y<h; y++ ) for( x=0,a=0; x<w; x++ ) {
      a += P.row(y)[x];
      s[size_t(y+1)*(w+1)+x+1] = s[size_t(y)*(w+1)+x+1]+a;
    }
  }
  double at( double x, double y ) const {
    int i,j; const double* p;
    x = x<0 ? 0 : x>w ? w : x; y = y<0 ? 0 : y>h ? h : y;
    i = int(x); j = int(y); if( i>=int(w) ) i = int(w)-1; if( j>=int(h) ) j = int(h)-1;
    x -= i; y -= j; p = s+size_t(j)*(w+1)+i;
    return (p[0]*(1-x)+p[1]*x)*(1-y)+(p[w+1]*(1-x)+p[w+2]*x)*y;
  }
  double mean( double x0, double y0, double x1, double y1 ) const {
    if( x0>x1 ) { double t=x0; x0=x1; x1=t; }
    if( y0>y1 ) { double t=y0; y0=y1; y1=t; }
    x0 = x0<0 ? 0 : x0>w-1.0 ? w-1.0 : x0; x1 = x1>w ? w : x1<x0+1e-3 ? x0+1e-3 : x1;
    y0 = y0<0 ? 0 : y0>h-1.0 ? h-1.0 : y0; y1 = y1>h ? h : y1<y0+1e-3 ? y0+1e-3 : y1;
    double a = (x1-x0)*(y1-y0);
    return a>0 ? (at(x1,y1)-at(x0,y1)-at(x1,y0)+at(x0,y0))/a : 0;
  }
};

struct Rect { double x0,y0,x1,y1; };

enum { NCLS = 4 };

struct Finder {
  const Frame *A; Frame *B;
  Grey a,b;                             // of A (not turned) and B
  double sx,sy;                         // pixels of A in one of a
  Rect  dst,dst1;                       // the part of B that is not black bars, and what it would be for all of A
  uint  m0,mn;                          // MCU rows of B to try with
  Sources SA; Predictor R;
  byte* cls[4]; uint n_cls[4][NCLS];    // each block of those rows: how much there is in it
  Params P; double best;                // what is best yet, about how many bits
  uint  comps;                          // for these components
  uint  f_four,f_down,f_up;             // CMYK of CMYK; RGB or grey of it; CMYK of RGB or grey
  uint  key,k_nr,black;                 // the component that tells most, as a bit; its number if f_up; Pipe.black then
  uint  f_plan;                         // Pipe.planar, when only that is looked at
  Pipe  all_M; double all_best;         // the best of those tried with all components
  double near;                          // so few that the way is right
  uint  tried;
  uint  f_new;                          // CoefModel2 is of use
  int   tilt[2];                        // Pipe.tilt for what is tried
  Map   try_map,real_map;               // those of what is judged, and of real
  Warp  real_warp; uint warp_id;        // real's; the last one used
  Vec<Warp> bent; Vec<double> bent_c;   // all that were tried, and what they took
  Vec<Tint*> tints; uint tint_id;       // all that may be in use; the last one used
  byte* own;                            // real's

  void init( const Frame& _A, Frame& _B ) {
    Plane Q; uint s;
    A=&_A; B=&_B; a.init(); b.init(); cells.v = 0; tried = 0; f_new = 1; tilt[0] = tilt[1] = 0; seen = 0; n_seen = m_seen = 0; all_best = 1e30; try_map.init(); real_map.init(); real_warp.init(); warp_id = 0; tints.init(); tint_id = 0; tint_d = 0; bent.init(); bent_c.init(); own = 0; rival_map.init(); for( s=0; s<DIM(rivals); s++ ) rivals[s].c = 1e30;
    memset( &P, 0, sizeof(P) );
    P.f_pad = pad_regular( *B );
    P.lw[0] = P.lw[1] = LW_DEF;
    // At least 1000 blocks, from the middle
    size_t n = 0;
    for( s=0; s<B->nc; s++ ) n += size_t(B->c[s].bw)*B->c[s].v;
    mn = uint( 1000/n )+3;
    if( mn*5/4>=B->mcuy ) mn = B->mcuy;
    m0 = (B->mcuy-mn)/2;
    f_four = Sources::four( *A, *B ); f_down = Sources::down( *A, *B ); f_up = Sources::up( *A, *B ); key = 1; k_nr = 0; black = 0;
    SA.init( A, B, 1 ); R.init( A, B, mn, &SA );
    classes(); f_plan = (f_four==0) && ((k_nr==0) || ((B->c[k_nr].h==B->maxh) && (B->c[k_nr].v==B->maxv)));
    near = double(n)*mn/2; if( near>200 ) near = 200; near *= double(mn)/B->mcuy;
    if( A->f_ok==0 ) return;
    // A about twice as large as B, and not huge
    for( s=0; (s<3) && (size_t(A->w>>(s+1))*(A->h>>(s+1))>=(size_t(B->w)*B->h*3+60000)); s++ );
    Q.init(); if( f_four ) inks( SA, s, Q ); else if( f_down ) luma( SA, s, Q ); else decode_plane( *A, 0, 8>>s, Q ); a.make( Q ); Q.done();
    sx = double(A->w)/a.w; sy = double(A->h)/a.h;
    if( f_four ) { Sources SB; SB.init( B, B ); inks( SB, 0, Q ); SB.done(); }
    else if( f_up ) { Sources SB; SB.init( B, A ); unblack( SB, Q ); SB.done(); } else decode_plane( *B, 0, 8, Q );
    b.make( Q ); Q.done();
    bars();
  }
  static void luma( Sources& S, uint shrink, Plane& Q ) {
    Pipe M; memset( &M, 0, sizeof(M) ); M.mode = PIX_PIXEL; M.shrink = shrink; M.simple = 1; M.planar = 1;
    const Plane& P = S.get( M, 1 )[0]; Q.alloc( P.w, P.h ); memcpy( Q.p, P.p, size_t(P.w)*P.h );
  }
  // The grey of what CMYK was made of, and how, by where the pixels are
  void unblack( Sources& S, Plane& Q ) {
    Pipe M; memset( &M, 0, sizeof(M) ); M.mode = PIX_PIXEL; M.simple = 1; M.neg = 2; uint l,m; double e[BL_ALL]; memset( e, 0, sizeof(e) );
    const Plane* P = S.get( M, 15 ); const byte *c = P[0].p, *g = P[1].p, *y = P[2].p, *k = P[3].p; size_t i; Q.alloc( P[0].w, P[0].h ); const size_t n = size_t(Q.w)*Q.h;
    for( i=0; i<n; i++ ) {
      l = m = c[i]; if( g[i]<l ) l = g[i]; if( g[i]>m ) m = g[i]; if( y[i]<l ) l = y[i]; if( y[i]>m ) m = y[i];
      e[BL_NONE] += 255-k[i]; e[BL_MOST] += 255-m; e[BL_TWICE] += absi( int(m)-k[i] ); e[BL_GREY] += 255-l;
    }
    black = BL_NONE; for( l=1; l<BL_GREY; l++ ) if( e[l]<e[black] ) black = l;
    if( e[BL_GREY]<=double(n)/2 ) black = BL_GREY;
    if( opt_v>1 ) printf( "  black: %.2f %.2f %.2f %.2f\n", e[0]/n, e[1]/n, e[2]/n, e[3]/n );
    for( i=0; i<n; i++ ) { m = (F16(0.29900)*c[i]+F16(0.58700)*g[i]+F16(0.11400)*y[i]+32768)>>16; Q.p[i] = byte( black==BL_TWICE ? m : (m*k[i]+127)/255 ); }
  }
  // How much ink there is, of all colours: one of them may be missing, and in YCCK they are
  // something else.
  static void inks( Sources& S, uint shrink, Plane& Q ) {
    Pipe M; memset( &M, 0, sizeof(M) ); M.mode = PIX_PIXEL; M.shrink = shrink; M.simple = 1; M.neg = 1;
    const Plane* p = S.get( M, 15 ); uint x,y; Q.alloc( p[0].w, p[0].h );
    for( y=0; y<Q.h; y++ ) { const byte *c = p[0].row(y), *m = p[1].row(y), *l = p[2].row(y), *k = p[3].row(y); byte* o = Q.row(y); for( x=0; x<Q.w; x++ ) o[x] = byte( (c[x]*54+m[x]*105+l[x]*20+k[x]*77)>>8 ); }
  }
  void done( void ) { uint i; free( cells.v ); free( seen ); free( tint_d ); a.done(); b.done(); R.done(); SA.done(); try_map.done(); rival_map.done(); for( i=0; i<4; i++ ) free( cls[i] ); }

  void classes( void ) {
    uint i,j,k,x,y; uint *s,*t; size_t n; const short* p;
    memset( n_cls, 0, sizeof(n_cls) ); double most=0,all;
    for( i=0; i<4; i++ ) {
      cls[i] = 0; if( i>=B->nc ) continue;
      const Comp& C = B->c[i]; n = size_t(C.bw)*C.v*mn;
      cls[i] = (byte*)malloc( n ); s = (uint*)malloc( n*sizeof(uint)*2 ); t = s+n;
      if( !cls[i] || !s ) out_of_memory();
      for( j=0,y=0; y<C.v*mn; y++ ) for( x=0; x<C.bw; x++,j++ ) {
        p = C.p+(size_t(y+m0*C.v)*C.bw+x)*64;
        for( s[j]=0,k=1; k<64; k++ ) s[j] += uint(absi(p[k]))*C.q[k];
      }
      if( f_four || f_up ) {
        for( all=0,j=0; j<n; j++ ) all += s[j]; if( all>most ) { most = all; key = 1u<<i; if( f_up ) k_nr = i; }
      }
      memcpy( t, s, n*sizeof(uint) ); qsort( t, n, sizeof(uint), cmp_uint );
      for( j=0,y=0; y<C.v*mn; y++ ) for( x=0; x<C.bw; x++,j++ ) {
        if( (x>=C.w8) || (y+m0*C.v>=C.h8) ) { cls[i][j] = 255; continue; }
        for( k=0; (k<NCLS-1) && (s[j]>=t[n*(k+1)/NCLS]) && (s[j]>0); k++ );
        cls[i][j] = byte(k); n_cls[i][k]++;
      }
      free(s);
    }
  }
  static int cmp_uint( const void* x, const void* y ) { uint a = *(const uint*)x, b = *(const uint*)y; return a<b ? -1 : a>b; }

  // What was tried: the search often comes back to the same
  struct Seen { Pipe M; uint comps; double c; } *seen; uint n_seen,m_seen;
  double estimate( const Pipe& M ) {
    uint i; double c;
    tried++;
    if( M.mode==PIX_FREE ) return estimate1( M );
    for( i=n_seen; i-->0; ) if( (seen[i].comps==comps) && (memcmp( &seen[i].M, &M, sizeof(M) )==0) ) return seen[i].c;
    c = estimate1( M );
    if( n_seen==m_seen ) { m_seen = m_seen*2+256; seen = (Seen*)realloc( seen, m_seen*sizeof(Seen) ); if( seen==0 ) out_of_memory(); }
    seen[n_seen].M = M; seen[n_seen].comps = comps; seen[n_seen++].c = c;
    return c;
  }

  // About how many bits the coefficients take: the entropy of what is off by d on
  // the average, for each frequency and class of blocks; with the prediction as it
  // is, or scaled to fit.
  double estimate1( const Pipe& M ) {
    uint i,j,k,c,x,y; double t0=0,t1=0; static double rr[64],rv[64]; static uint d0[NCLS][64],d1[NCLS][64]; int g[64];
#if !F_AVX2
    int v,m;
#endif
    R.run( M, m0, comps );
    for( i=0; i<B->nc; i++ ) {
      if( ((comps>>i)&1)==0 ) continue;
      const Comp& C = B->c[i]; const uint ok = R.ok[i];
      memset( d0, 0, sizeof(d0) ); memset( d1, 0, sizeof(d1) );
      for( k=0; k<64; k++ ) { rr[k] = rv[k] = 16.0*PF1*PF1; g[k] = PF1; }
      if( ok ) for( j=0,y=m0*C.v; y<(m0+mn)*C.v; y++ ) for( x=0; x<C.bw; x++,j++ ) {
        if( cls[i][j]>=NCLS ) continue;
        const int* r = R.block( i, x, y ); const short* p = C.p+(size_t(y)*C.bw+x)*64;
#if F_AVX2
        const D4 pf = _mm256_set1_pd( PF1 );                 // (all whole numbers, and less than 2^53)
        for( k=0; k<64; k+=4 ) {
          const D4 e = _mm256_cvtepi32_pd( _mm_loadu_si128( (const __m128i*)(r+k) ) ), f = _mm256_cvtepi32_pd( _mm_cvtepi16_epi32( _mm_loadl_epi64( (const __m128i*)(p+k) ) ) );
          _mm256_storeu_pd( rr+k, _mm256_add_pd( _mm256_loadu_pd( rr+k ), _mm256_mul_pd( e, e ) ) );
          _mm256_storeu_pd( rv+k, _mm256_add_pd( _mm256_loadu_pd( rv+k ), _mm256_mul_pd( _mm256_mul_pd( e, f ), pf ) ) );
        }
#else
        for( k=0; k<64; k++ ) { double e = r[k]; rr[k] += e*e; rv[k] += e*p[k]*PF1; }
#endif
      }
      for( k=0; k<64; k++ ) { double e = rv[k]/rr[k]; g[k] = int( (e<0 ? 0 : e>4 ? 4 : e)*4096 ); }
      for( j=0,y=m0*C.v; y<(m0+mn)*C.v; y++ ) for( x=0; x<C.bw; x++,j++ ) {
        if( (c=cls[i][j])>=NCLS ) continue;
        const int* r = R.block( i, x, y ); const short* p = C.p+(size_t(y)*C.bw+x)*64;
#if F_AVX2
        const I8 half = _mm256_set1_epi64x( sqword(1)<<(PF+11) );
        for( k=0; k<64; k+=8 ) {
          const V8 v = V8( _mm256_cvtepi16_epi32( _mm_loadu_si128( (const __m128i*)(p+k) ) ) ), m = ok ? V8( ld( r+k ) ) : V8( _mm256_setzero_si256() );
          const V8 e = v-((m*2+V8( _mm256_sign_epi32( _mm256_set1_epi32( 1 ), I8(m) ) )+int(PF1))>>(PF+1));
          st( d0[c]+k, _mm256_add_epi32( ld( d0[c]+k ), _mm256_abs_epi32( I8(e) ) ) );
          const I8 h = ld( g+k ), a = _mm256_srli_epi64( _mm256_add_epi64( _mm256_mul_epi32( I8(m), h ), half ), PF+12 );
          const I8 b = _mm256_srli_epi64( _mm256_add_epi64( _mm256_mul_epi32( _mm256_srli_epi64( I8(m), 32 ), _mm256_srli_epi64( h, 32 ) ), half ), PF+12 );
          const I8 f = _mm256_blend_epi32( a, _mm256_slli_epi64( b, 32 ), 0xAA );         // the low halves, which is all there is
          st( d1[c]+k, _mm256_add_epi32( ld( d1[c]+k ), _mm256_abs_epi32( _mm256_sub_epi32( I8(v), f ) ) ) );
        }
#else
        for( k=0; k<64; k++ ) {
          m = ok ? r[k] : 0; v = p[k];
          d0[c][k] += uint( absi( v-shr( m*2+(m>0)-(m<0)+PF1, PF+1 ) ) );
          d1[c][k] += uint( absi( v-int( (sqword(m)*g[k]+(1<<(PF+11)))>>(PF+12) ) ) );
        }
#endif
      }
      for( c=0; c<NCLS; c++ ) for( k=0; k<64; k++ ) { t0 += entropy( n_cls[i][c], d0[c][k] ); t1 += entropy( n_cls[i][c], d1[c][k] ); }
    }
    return t0<t1+50 ? t0 : t1+50;
  }
  static double entropy( uint n, uint d ) {
    if( d==0 ) return 0;
    double m = double(d)/n;
    return n*(log2( 1+m )+m*log2( 1+1/m )+m/(1+m));
  }

  enum { BLACK = 8 };
  void bars( void ) {
    uint t=0,l=0,r=b.w,e=b.h,i,ok=0; const double k=20;
    dst.x0 = 0; dst.y0 = 0; dst.x1 = b.w; dst.y1 = b.h;
    while( (t<b.h/3) && (b.mean( 0, t, b.w, t+1 )<k) ) t++;
    while( (e>b.h*2/3) && (b.mean( 0, e-1, b.w, e )<k) ) e--;
    while( (l<b.w/3) && (b.mean( l, 0, l+1, b.h )<k) ) l++;
    while( (r>b.w*2/3) && (b.mean( r-1, 0, r, b.h )<k) ) r--;
    // Not both: the image itself may be dark there.  The one that gives A's shape, unless it
    // takes both to do that.
    const double w = b.w, h = b.h, R = double(A->w)/A->h;
    double x = (t>1) && (e<b.h-1) ? shape( w/(e-t), R ) : 9, y = (l>1) && (r<b.w-1) ? shape( (double(r)-l)/h, R ) : 9;
    const double z = (x<9) && (y<9) ? shape( (double(r)-l)/(e-t), R ) : 9;
    if( (z<0.05) && (z<x*0.25) && (z<y*0.25) ) { dst.x0 = l; dst.y0 = t; dst.x1 = r; dst.y1 = e; dst1 = dst; return; }
    dst1 = dst;
    if( (x>0.3) && (y>0.3) ) ;
    // There may be a dark line or two next to them
    else if( x<y ) {
      dst.y0 = t; dst.y1 = e; x = floor( w*(w/(e-t)>1 ? 1/shape_of( R ) : shape_of( R ))+0.5 ); y = floor( (h-x)/2 );
      dst1 = dst; if( (t>=y-3) && (e<=y+x+3) && (y>=1) ) { dst1.y0 = y; dst1.y1 = y+x; ok = 1; }
    } else {
      dst.x0 = l; dst.x1 = r; x = floor( h*((double(r)-l)/h>1 ? shape_of( R ) : 1/shape_of( R ))+0.5 ); y = floor( (w-x)/2 );
      dst1 = dst; if( (l>=y-3) && (r<=y+x+3) && (y>=1) ) { dst1.x0 = y; dst1.x1 = y+x; ok = 1; }
    }
    // Or many, if it is of the night: so is it black where they would be?
    for( i=0; (i<2) && (ok==0); i++ ) {
      const double s = i ? 1/R : R; Rect f; f.x0 = f.y0 = 0; f.x1 = w; f.y1 = h;
      if( w/s<h ) { x = floor( w/s+0.5 ); y = floor( (h-x)/2 ); ok = (y>=1) && (t>=y-3) && (e<=y+x+3) && (b.mean( 0, 0, w, y )<BLACK) && (b.mean( 0, y+x, w, h )<BLACK); f.y0 = y; f.y1 = y+x; }
      else        { x = floor( h*s+0.5 ); y = floor( (w-x)/2 ); ok = (y>=1) && (l>=y-3) && (r<=y+x+3) && (b.mean( 0, 0, y, h )<BLACK) && (b.mean( y+x, 0, w, h )<BLACK); f.x0 = y; f.x1 = y+x; }
      if( ok ) { dst1 = f; if( !f_bars() ) dst = f; }
    }
  }
  static double shape_of( double r ) { return r>1 ? r : 1/r; }
  static double shape( double r, double R ) { return fabs( log( shape_of( r )/shape_of( R ) ) ); }
  uint f_bars( void ) const { return (dst.x0>0) || (dst.y0>0); }

  double tw( uint g ) const { return g&4 ? A->h : A->w; }
  double th( uint g ) const { return g&4 ? A->w : A->h; }

  // How well part q of A turned by g fits part d of B, compared as nx*ny
  // pixels: the correlation.
  struct Cells { Rect d; uint nx,ny; double* v; } cells;    // B's pixels, as they were last time
  double fit( uint g, const Rect& q, const Rect& d, uint nx, uint ny ) {
    double sa=0,sb=0,aa=0,bb=0,ab=0,u,v,x0,x1,y0,y1,t; uint x,y; double W=tw(g),H=th(g), n=double(nx)*ny;
    const double dx = (q.x1-q.x0)/nx, dy = (q.y1-q.y0)/ny, ex = (d.x1-d.x0)/nx, ey = (d.y1-d.y0)/ny;
    if( (cells.v==0) || (cells.nx!=nx) || (cells.ny!=ny) || memcmp( &cells.d, &d, sizeof(d) ) ) {
      free( cells.v ); cells.v = (double*)malloc( size_t(nx)*ny*sizeof(double) ); if( cells.v==0 ) out_of_memory();
      cells.d = d; cells.nx = nx; cells.ny = ny;
      for( y=0; y<ny; y++ ) for( x=0; x<nx; x++ ) cells.v[y*nx+x] = b.mean( d.x0+ex*x, d.y0+ey*y, d.x0+ex*(x+1), d.y0+ey*(y+1) );
    }
    for( y=0; y<ny; y++ ) for( x=0; x<nx; x++ ) {
      v = cells.v[y*nx+x];
      x0 = q.x0+dx*x; x1 = x0+dx; y0 = q.y0+dy*y; y1 = y0+dy;
      if( g&1 ) { x0 = W-x0; x1 = W-x1; }
      if( g&2 ) { y0 = H-y0; y1 = H-y1; }
      if( g&4 ) { t=x0; x0=y0; y0=t; t=x1; x1=y1; y1=t; }
      u = a.mean( x0/sx, y0/sy, x1/sx, y1/sy );
      sa += u; sb += v; aa += u*u; bb += v*v; ab += u*v;
    }
    aa -= sa*sa/n; bb -= sb*sb/n; ab -= sa*sb/n;
    return (aa>1e-3) && (bb>1e-3) ? ab/sqrt( aa*bb ) : 0;
  }
  // At most n of them, but 4 for the short side of a strip: with one it would be the
  // same when mirrored.
  static void grid( const Rect& d, uint n, uint& nx, uint& ny ) {
    double w = d.x1-d.x0, h = d.y1-d.y0, k = n/(w>h ? w : h);
    if( k>1 ) k = 1;
    nx = cells_of( w, w*k ); ny = cells_of( h, h*k );
  }
  static uint cells_of( double all, double x ) { const double least = all<4 ? all : 4; x = floor( (x<least ? least : x)+0.5 ); return x<1 ? 1 : uint(x); }

  // Move the sides of q as long as that helps, by step (of B's pixels) and less.
  double refine( uint g, Rect& q, const Rect& d, uint n, double step, double end ) {
    uint nx,ny,i,k,ok; Rect t; double c,m, kx = (q.x1-q.x0)/(d.x1-d.x0), ky = (q.y1-q.y0)/(d.y1-d.y0);
    grid( d, n, nx, ny );
    m = fit( g, q, d, nx, ny );
    for( ; step>=end; step/=2 ) for( k=0,ok=1; ok && (k<40); k++ ) for( ok=0,i=0; i<16; i++ ) {
      double e = i&1 ? -step : step;
      t = q;
      switch( i>>1 ) {
      case 0: t.x0 += e*kx; t.x1 += e*kx; break;
      case 1: t.y0 += e*ky; t.y1 += e*ky; break;
      case 2: t.x0 -= e*kx; t.x1 += e*kx; t.y0 -= e*ky*(d.y1-d.y0)/(d.x1-d.x0); t.y1 += e*ky*(d.y1-d.y0)/(d.x1-d.x0); break;
      case 3: t.x0 -= e*kx; break;
      case 4: t.x1 += e*kx; break;
      case 5: t.y0 -= e*ky; break;
      case 6: t.y1 += e*ky; break;
      case 7: continue;
      }
      if( (t.x1-t.x0<4) || (t.y1-t.y0<4) || (t.x0<-1-kx) || (t.y0<-1-ky) || (t.x1>tw(g)+1+kx) || (t.y1>th(g)+1+ky) ) continue;
      c = fit( g, t, d, nx, ny );
      if( c>m+1e-7 ) { m = c; q = t; ok = 1; }
    }
    return m;
  }

  // Not the same scale in both directions?
  double stretched( uint g, Rect& q, const Rect& d ) {
    uint nx,ny; int i,j; Rect t, o = q; double c,m;
    grid( d, 48, nx, ny ); m = fit( g, q, d, nx, ny );
    for( i=-4; i<=4; i++ ) for( j=0; j<2; j++ ) {
      const double k = pow( 1.07, i )/2, x = (o.x0+o.x1)/2, y = (o.y0+o.y1)/2;
      t = o; if( j ) { t.x0 = x-(o.x1-o.x0)*k; t.x1 = x+(o.x1-o.x0)*k; } else { t.y0 = y-(o.y1-o.y0)*k; t.y1 = y+(o.y1-o.y0)*k; }
      if( (t.x0<0) || (t.y0<0) || (t.x1>tw(g)) || (t.y1>th(g)) ) continue;
      refine( g, t, d, 32, 2, 0.5 );
      c = fit( g, t, d, nx, ny ); if( c>m ) { m = c; q = t; }
    }
    return m;
  }

  // B anywhere in A, at any scale from that which just fits to 1:1.
  double anywhere( uint& g0, Rect& q0, const Rect& d ) const {
    uint g,x,y,i,j,nx,ny,mx,my; int sa,ab,u; uint aa; double s,s1,c,m=0,W,H,sb,bb,v; double w = d.x1-d.x0, h = d.y1-d.y0;
    short *t,*o;                        // in 1/8, so that sums of 400 squares fit
    grid( d, 20, nx, ny );
    t = (short*)malloc( size_t(nx)*ny*sizeof(short) ); if( t==0 ) out_of_memory();
    for( sb=bb=0,j=0; j<ny; j++ ) for( i=0; i<nx; i++ ) {
      v = t[j*nx+i] = short( b.mean( d.x0+w*i/nx, d.y0+h*j/ny, d.x0+w*(i+1)/nx, d.y0+h*(j+1)/ny )*8 );
      sb += v; bb += v*v;
    }
    bb -= sb*sb/(nx*ny);
    for( g=0; g<8; g++ ) {
      W = tw(g); H = th(g);
      s1 = W/w<H/h ? W/w : H/h;
      for( s=s1; ; s/=1.1 ) {
        if( s<1 ) { if( s>1/1.1 ) s = 1; else break; }
        // A in cells of the size that those of t have at this scale
        double cx = s*w/nx, cy = s*h/ny;
        mx = uint( W/cx+0.01 ); my = uint( H/cy+0.01 );
        if( (mx<nx) || (my<ny) || (size_t(mx)*my>250000) ) continue;
        o = (short*)malloc( size_t(mx)*my*sizeof(short) ); if( o==0 ) out_of_memory();
        for( y=0; y<my; y++ ) for( x=0; x<mx; x++ ) {
          double x0 = cx*x, x1 = x0+cx, y0 = cy*y, y1 = y0+cy, z;
          if( g&1 ) { x0 = W-x0; x1 = W-x1; }
          if( g&2 ) { y0 = H-y0; y1 = H-y1; }
          if( g&4 ) { z=x0; x0=y0; y0=z; z=x1; x1=y1; y1=z; }
          o[size_t(y)*mx+x] = short( a.mean( x0/sx, y0/sy, x1/sx, y1/sy )*8 );
        }
        for( y=0; y+ny<=my; y++ ) for( x=0; x+nx<=mx; x++ ) {
          for( sa=aa=ab=0,j=0; j<ny; j++ ) {
            const short *p = o+size_t(y+j)*mx+x, *r = t+j*nx;
            for( i=0; i<nx; i++ ) { u = p[i]; sa += u; aa += uint(u*u); ab += u*r[i]; }
          }
          const double va = aa-double(sa)*sa/(nx*ny), vab = ab-sa*sb/(nx*ny);
          c = (va>64) && (bb>64) ? vab/sqrt( va*bb ) : 0;
          if( c>m ) { m = c; g0 = g; q0.x0 = cx*x; q0.y0 = cy*y; q0.x1 = q0.x0+s*w; q0.y1 = q0.y0+s*h; }
        }
        free(o);
      }
    }
    free(t);
    return m;
  }

  // If part q of A is part e of B, what part of A is all of B (which is put in q), and
  // which whole pixels of B that leaves: others are not in A.
  Rect beyond( uint g, Rect& q, const Rect& e, const Rect& all ) const {
    const double kx = (q.x1-q.x0)/(e.x1-e.x0), ky = (q.y1-q.y0)/(e.y1-e.y0); Rect d = all; double n;
    q.x0 -= (e.x0-all.x0)*kx; q.x1 += (all.x1-e.x1)*kx; q.y0 -= (e.y0-all.y0)*ky; q.y1 += (all.y1-e.y1)*ky;
    #define CUT(v,k) if( (n=ceil( (v)/(k)-0.5 ))>0 )
    CUT( -q.x0,       kx ) { d.x0 += n; q.x0 += n*kx; }
    CUT( -q.y0,       ky ) { d.y0 += n; q.y0 += n*ky; }
    CUT( q.x1-tw( g ), kx ) { d.x1 -= n; q.x1 -= n*kx; }
    CUT( q.y1-th( g ), ky ) { d.y1 -= n; q.y1 -= n*ky; }
    #undef CUT
    return d;
  }

  // --- Not quite upright, as with scans.

  // Moves part q of A (turned by g, then put upright by ti) so that it fits part d of B
  // best: least squares, for how much pixels are off by how steep it is there.  With
  // f_tilt ti changes, too.  Returns how bad it is then: the mean log2 of what is
  // left, squared.
  double align( uint g, Rect& q, double* ti, const Rect& d, uint f_tilt ) const {
    enum { M = 8, MOST = 40000 }; static const uint size[] = { 48, 120, 300, 750 };
    uint l,j,k,m,x,y,nx,ny,n; double G[M][M+1],o[M],bad=1e30; const double W = tw(g), H = th(g);
    double gain=1, off=0;
    for( l=0; l<DIM(size); l++ ) {
      if( l ) { grid( d, size[l-1], x, y ); }
      grid( d, size[l], nx, ny ); if( l && (nx==x) && (ny==y) ) break;
      const uint every = uint( size_t(nx)*ny/MOST )+1;
      double spread = 1e4;                                   // what is off by more counts less
      for( uint step=0; step<(l ? 6 : 30); step++ ) {
        const double ex = (d.x1-d.x0)/nx, ey = (d.y1-d.y0)/ny, kx = (q.x1-q.x0)/nx, ky = (q.y1-q.y0)/ny;
        double s=0,ss=0; memset( G, 0, sizeof(G) );
        for( n=0,y=0; y<ny; y++ ) for( x=(y*7)%every; x<nx; x+=every ) {
          const double X = q.x0+kx*(x+0.5)-W/2, Y = q.y0+ky*(y+0.5)-H/2, yy = Y+ti[1]*X, xx = X+ti[0]*yy;
          if( (fabs( xx )>W/2-kx) || (fabs( yy )>H/2-ky) ) continue;
          const double v = b.mean( d.x0+ex*x, d.y0+ey*y, d.x0+ex*(x+1), d.y0+ey*(y+1) );
          const double u = grey( g, xx, yy, kx, ky, W, H );
          const double e = v-gain*u-off, w = 1/(e*e+spread);
          s += e*e*w; ss += w; bad = n ? bad : 0; bad += log2( e*e+4 ); n++;
          const double gx = (grey( g, xx+kx/2, yy, kx, ky, W, H )-grey( g, xx-kx/2, yy, kx, ky, W, H ))/kx, gy = (grey( g, xx, yy+ky/2, kx, ky, W, H )-grey( g, xx, yy-ky/2, kx, ky, W, H ))/ky;
          const double f[M+1] = { gx, gx*X/W, gy, gy*Y/H, gx*Y/H, gy*X/W, u, 1, v };
          for( j=0; j<M; j++ ) for( k=j; k<=M; k++ ) G[j][k] += f[j]*f[k]*w;
        }
        if( n<100 ) return 1e30;
        bad /= n; spread = s/ss*2+1;
        if( f_tilt==0 ) for( j=4; j<6; j++ ) { for( k=0; k<=M; k++ ) { if( k>j ) G[j][k] = 0; if( k<j ) G[k][j] = 0; } G[j][j] = 1; }
        for( j=0; j<M; j++ ) { G[j][j] += G[j][j]*1e-7+1e-12; for( k=0; k<j; k++ ) G[j][k] = G[k][j]; }
        for( j=0; j<M; j++ ) for( k=j+1; k<M; k++ ) { const double e = G[k][j]/G[j][j]; for( m=j; m<=M; m++ ) G[k][m] -= e*G[j][m]; }
        for( j=M; j-->0; ) { o[j] = G[j][M]; for( k=j+1; k<M; k++ ) o[j] -= G[j][k]*o[k]; o[j] /= G[j][j]; }
        if( !(o[6]>0.1) || (o[6]>10) ) return 1e30;          // (not alike at all)
        gain = o[6]; off = o[7]; for( j=0; j<6; j++ ) o[j] /= gain;
        // Not farther than two cells at a time
        double most = (fabs( o[0] )+fabs( o[1] )/2+fabs( o[4] )/2)/kx, z = (fabs( o[2] )+fabs( o[3] )/2+fabs( o[5] )/2)/ky; if( z>most ) most = z;
        const double by = most>2 ? 2/most : 1; for( j=0; j<6; j++ ) o[j] *= by;
        const double x0 = q.x0-W/2, x1 = q.x1-W/2, y0 = q.y0-H/2, y1 = q.y1-H/2;
        q.x0 += o[0]+o[1]*x0/W; q.x1 += o[0]+o[1]*x1/W; q.y0 += o[2]+o[3]*y0/H; q.y1 += o[2]+o[3]*y1/H;
        ti[0] += o[4]/H; ti[1] += o[5]/W;
        if( (q.x1-q.x0<4) || (q.y1-q.y0<4) || (q.x0<-W/8) || (q.y0<-H/8) || (q.x1>W*9/8) || (q.y1>H*9/8) || (fabs( ti[0] )>0.12) || (fabs( ti[1] )>0.12) ) return 1e30;
        if( (step>1) && (most<0.002) ) break;
      }
      if( f_tilt && (l>=1) && (nx+ny>=200) && (at_edges( q, ti, d )<0.04) ) break;      // it is upright
    }
    return bad;
  }
  // The mean of w x h pixels around x,y (from the middle) of A turned by g, W x H
  double grey( uint g, double x, double y, double w, double h, double W, double H ) const {
    double x0 = x+(W-w)/2, x1 = x0+w, y0 = y+(H-h)/2, y1 = y0+h, z;
    if( g&1 ) { x0 = W-x0; x1 = W-x1; }
    if( g&2 ) { y0 = H-y0; y1 = H-y1; }
    if( g&4 ) { z=x0; x0=y0; y0=z; z=x1; x1=y1; y1=z; }
    return a.mean( x0/sx, y0/sy, x1/sx, y1/sy );
  }

  // By how many of B's pixels a tilt moves what is at the edges
  static double at_edges( const Rect& q, const double* ti, const Rect& d ) {
    const double w = q.x1-q.x0, h = q.y1-q.y0, u = fabs( ti[0] )*h/w*(d.x1-d.x0)/2, v = fabs( ti[1] )*w/h*(d.y1-d.y0)/2;
    return u>v ? u : v;
  }

  // Is part d of B from A that is not upright?  Then q is changed to what fits best with
  // that, which is left in tilt[].
  uint tilted( uint g, Rect& q, const Rect& d ) {
    double ti[2] = { 0, 0 }, c[2]; Rect p[2] = { q, q }; Pipe M; uint i; const double w = d.x1-d.x0, h = d.y1-d.y0;
    if( align( g, p[1], ti, d, 1 )>=1e30 ) return 0;
    const double off = at_edges( p[1], ti, d );
    if( opt_v>1 ) printf( "  tilt %.5f %.5f, by %.3f: %.2f,%.2f-%.2f,%.2f\n", ti[0], ti[1], off, p[1].x0, p[1].y0, p[1].x1, p[1].y1 );
    if( off<0.1 ) return 0;
    double t0[2] = { 0, 0 }; align( g, p[0], t0, d, 0 );
    memset( &M, 0, sizeof(M) ); M.mode = PIX_PIXEL; simplest( M ); M.turn = byte(g); M.filter = FLT_AREA; comps = key;
    while( (M.shrink<3) && (q.x1-q.x0>=w*(2<<M.shrink)) && (q.y1-q.y0>=h*(2<<M.shrink)) ) M.shrink++;
    for( i=0; i<2; i++ ) { tilt[0] = i ? tilt_of( ti[0] ) : 0; tilt[1] = i ? tilt_of( ti[1] ) : 0; best = 1e30; set_box( M, p[i], d ); attempt( M ); c[i] = best; }
    if( c[1]<c[0]*0.99 ) { q = p[1]; return 1; }
    tilt[0] = tilt[1] = 0;
    return 0;
  }
  static int tilt_of( double t ) { return int( floor( t*(1<<TIB)/16+0.5 ) )*16; }    // not finer than makes a difference

  // --- Trying.

  // By the components as they are: takes less, and is about the same but for CMYK, which may
  // be of YCCK, and if the one that tells most has fewer pixels.
  void simplest( Pipe& M ) const { M.planar = f_plan; M.neg = f_four; M.black = black; }

  // Nothing left to gain?
  uint exact( void ) const { return best<=near; }
  double estimate_all( const Params& Q ) { if( Q.M.mode==PIX_NONE ) return 1e30; comps = 15; return estimate( Q.M ); }

  uint attempt( const Pipe& M ) {
    double c;
    if( (best<=0) || !Predictor::valid( *A, *B, M ) ) return 0;
    c = estimate( M );
    if( opt_v>1 ) show( M, c/8 );
    if( (comps==15) && (c<all_best) ) { all_best = c; all_M = M; }
    if( c>=best ) return 0;
    best = c; P.M = M;
    return 1;
  }
  static void show( const Pipe& M, double c ) {
    if( M.tint ) printf( "  colours by %u points each way%s;", (1u<<M.tint->lev)+1, M.early ? " before it" : "" );
    if( M.warp ) printf( "  bent, %ux%u points %u apart,", M.warp->nx, M.warp->ny, M.warp->step );
    if( M.mode==PIX_NONE ) printf( "  no prediction" );
    else if( M.mode==PIX_COEF ) printf( "  coefficients, turn %s, from %i,%i", turn_name[M.turn], M.box[0]/FX, M.box[1]/FX );
    else if( M.mode==PIX_FREE ) {
      const Map& m = *M.map; uint i;
      if( M.tilt[0] || M.tilt[1] ) printf( "  tilt %.5f %.5f,", double(M.tilt[0])/(1<<TIB), double(M.tilt[1])/(1<<TIB) );
      printf( "  measured, turn %s, to %i,%i-%i,%i", turn_name[M.turn], M.dst[0], M.dst[1], M.dst[2], M.dst[3] );
      for( i=0; i<2; i++ ) {
        const uint n = m.n[i]; const double p = double(m.pitch[i])/(1<<MPB);
        printf( "%s, %s %.2f-%.2f %s%.4f, filter by %.2f", i ? "" : M.shrink==0 ? "" : M.shrink==1 ? ", from 1/2" : M.shrink==2 ? ", from 1/4" : ", from 1/8", i ? "rows" : "columns", double(m.where( i, 0 ))/FX, double(m.where( i, n-1 ))/FX, m.line[i] ? "each " : m.even[i] ? "evenly on a grid of " : "on a grid of ", p, double(m.dist[0][i])/(1<<KSB) );
      }
    } else {
      if( M.tilt[0] || M.tilt[1] ) printf( "  tilt %.5f %.5f,", double(M.tilt[0])/(1<<TIB), double(M.tilt[1])/(1<<TIB) );
      printf( "  %s, turn %s, 1/%u, %.2f,%.2f-%.2f,%.2f to %i,%i-%i,%i, %s%s%s%s%s%s%s%s%s", M.planar ? "planes" : "pixels", turn_name[M.turn], 1u<<M.shrink,
        double(M.box[0])/FX, double(M.box[1])/FX, double(M.box[2])/FX, double(M.box[3])/FX, M.dst[0], M.dst[1], M.dst[2], M.dst[3],
        M.thumb==TH_IM ? "-thumbnail" : flt_name[M.filter],
        M.thumb==TH_GAP ? " after averaging" : "", M.fine==1 ? " fine" : M.fine==2 ? " fine, columns first" : M.fine ? " columns first" : "", M.clip ? " of that part alone" : "", M.bgr ? ", red and blue swapped" : M.neg ? ", inverted" : "", M.black==BL_MOST ? ", with black" : M.black==BL_TWICE ? ", black added" : M.black ? ", only black" : "", M.simple ? ", simple upsampling" : "",
        M.cosited==1 ? ", point chroma" : M.cosited ? ", cosited chroma" : "", M.dct==DCT_IFAST ? ", ifast" : M.dct ? ", exact dct" : "" );
    }
    printf( ": %.1f\n", c );
  }

  static int fx( double x ) { return int( floor( x*FX+0.5 ) ); }
  static int fx6( double x ) { return int( floor( x*64+0.5 ) )*(FX/64); }      // not finer than makes a difference
  // The box in the image as it is shrunk.  Its size is rounded up, so that there may
  // be part of a pixel at the end that is not of the image; f_whole: with that.
  void set_box( Pipe& M, const Rect& q, const Rect& d, uint f_whole=0 ) const {
    double k = 1.0/(1u<<M.shrink),ox,oy; uint w,h;
    for( w=0; w<2; w++ ) M.tilt[w] = M.mode==PIX_COEF ? 0 : tilt[w];
    default_box( *A, *B, M );
    if( M.mode==PIX_COEF ) {
      // Whole MCUs.  jpegtran begins with the last one that is.
      const int mw = 8*int(M.turn&4 ? A->maxv : A->maxh), mh = 8*int(M.turn&4 ? A->maxh : A->maxv);
      const int x = int( floor( q.x0+0.5 ) )-(M.turn&1 ? int(tw(M.turn))%mw : 0), y = int( floor( q.y0+0.5 ) )-(M.turn&2 ? int(th(M.turn))%mh : 0);
      M.box[0] = x<=0 ? 0 : (x+mw/2)/mw*mw*FX; M.box[1] = y<=0 ? 0 : (y+mh/2)/mh*mh*FX;
      M.box[2] = M.box[0]+int(B->w)*FX; M.box[3] = M.box[1]+int(B->h)*FX;
      return;
    }
    M.dst[0] = int(d.x0); M.dst[1] = int(d.y0); M.dst[2] = int(d.x1); M.dst[3] = int(d.y1);
    Predictor::source_size( *A, M, w, h );
    ox = M.turn&1 ? w-tw(M.turn)*k : 0; oy = M.turn&2 ? h-th(M.turn)*k : 0;
    if( !f_whole || (q.x0!=0) || (q.x1!=tw(M.turn)) ) { M.box[0] = fx( q.x0*k+ox ); M.box[2] = fx( q.x1*k+ox ); }
    if( !f_whole || (q.y0!=0) || (q.y1!=th(M.turn)) ) { M.box[1] = fx( q.y0*k+oy ); M.box[3] = fx( q.y1*k+oy ); }
  }
  // The box in A itself.
  Rect box_of( const Pipe& M ) const {
    Rect q; double k = 1u<<M.shrink,ox,oy; uint w,h;
    Predictor::source_size( *A, M, w, h );
    ox = M.turn&1 ? w-tw(M.turn)/k : 0; oy = M.turn&2 ? h-th(M.turn)/k : 0;
    q.x0 = (double(M.box[0])/FX-ox)*k; q.x1 = (double(M.box[2])/FX-ox)*k;
    q.y0 = (double(M.box[1])/FX-oy)*k; q.y1 = (double(M.box[3])/FX-oy)*k;
    return q;
  }

  void run( void ) {
    uint g,i,nx,ny; double c,m,whole=0; Rect q,full,d,all; uint bg=0,f_tilt=0; Rect bq,bd; Params none = P;
    real_best = 1e30; judge( none );
    if( A->f_ok==0 ) { model(); P = real; return; }
    all.x0 = all.y0 = 0; all.x1 = B->w; all.y1 = B->h; bq = bd = all;
    // 1. Which way up, if all of A is all of B, or all but its bars, or the middle of A is
    for( m=-1,g=0; g<8; g++ ) for( i=0; i<6; i++ ) {
      if( i==0 ) whole = 0;
      if( (i%3) && (!f_bars() || ((whole>0.97) && (tw(g)==B->w) && (th(g)==B->h))) ) continue;   // (A has them too)
      d = i%3==1 ? dst1 : i%3 ? dst : all;
      full.x0 = full.y0 = 0; full.x1 = tw(g); full.y1 = th(g); q = full;
      double ra = (full.x1*(d.y1-d.y0))/(full.y1*(d.x1-d.x0));
      if( i>=3 ) {
        if( (ra<1.02) && (ra>0.98) ) continue;
        if( ra>1 ) { q.x0 = floor( (full.x1-full.x1/ra)/2 ); q.x1 = full.x1-q.x0; }
        else       { q.y0 = floor( (full.y1-full.y1*ra)/2 ); q.y1 = full.y1-q.y0; }
      } else if( (ra<0.7) || (ra>1.4) ) continue;
      grid( d, 48, nx, ny );
      c = fit( g, q, d, nx, ny );
      if( opt_v>1 ) printf( "  %s %u: %.4f\n", turn_name[g], i, c );
      if( i==0 ) whole = c;
      if( c>m ) { m = c; bg = g; bq = q; bd = d; }
    }
    q = bq;
    if( m>0.5 ) m = refine( bg, q, bd, 48, 2, 0.25 );
    if( m<0.93 ) {
      Rect t; uint tg=0;
      c = anywhere( tg, t, f_bars() ? dst : all );
      if( opt_v>1 ) printf( "  anywhere: %.4f %s %.1f,%.1f-%.1f,%.1f\n", c, turn_name[tg], t.x0, t.y0, t.x1, t.y1 );
      if( c>m*0.9 ) {
        c = refine( tg, t, f_bars() ? dst : all, 40, 2, 0.12 );
        if( c>m ) { m = c; bg = tg; bq = q = t; bd = f_bars() ? dst : all; }
      }
    }
    if( (m<0.93) && !f_bars() ) {
      // B may show more than there is in A, so where is the middle of B?
      Rect t,e; uint tg=0; e.x0 = all.x1/8; e.y0 = all.y1/8; e.x1 = all.x1-e.x0; e.y1 = all.y1-e.y0;
      c = anywhere( tg, t, e ); if( c>m*0.9 ) c = refine( tg, t, e, 40, 2, 0.12 );
      if( c>m ) {
        d = beyond( tg, t, e, all ); c = refine( tg, t, d, 48, 1, 0.12 );
        if( opt_v>1 ) printf( "  the middle: %.4f %s %.1f,%.1f-%.1f,%.1f to %.0f,%.0f-%.0f,%.0f\n", c, turn_name[tg], t.x0, t.y0, t.x1, t.y1, d.x0, d.y0, d.x1, d.y1 );
        if( c>m ) { m = c; bg = tg; bq = q = t; bd = d; }
      }
    }
    if( m<0.7 ) {
      f_tilt = tilted( bg, q, bd );
      if( f_tilt==0 ) m = stretched( bg, q, bd );
      if( opt_v>1 ) printf( "  at best %.4f\n", m );
      if( (m<0.7) && !related( bg, q, bd ) ) { tilt[0] = tilt[1] = 0; widths(); model(); P = real; if( opt_v ) report(); return; }
    }
    if( f_tilt==0 ) {
      m = refine( bg, q, bd, 160, 0.5, 0.03 );
      if( m<0.97 ) { m = stretched( bg, q, bd ); m = refine( bg, q, bd, 160, 0.5, 0.03 ); }
    }
    if( opt_v>1 ) printf( "  turn %s, %.2f,%.2f-%.2f,%.2f of %.0fx%.0f to %.0f,%.0f-%.0f,%.0f: %.4f\n", turn_name[bg], q.x0,q.y0,q.x1,q.y1, tw(bg),th(bg), bd.x0,bd.y0,bd.x1,bd.y1, m );
    // 2.  If the size is the same it may be all of A, though a part of it looked better, as
    // when the image is dark and that was taken for bars.
    full.x0 = full.y0 = 0; full.x1 = tw(bg); full.y1 = th(bg); i = 0;
    if( (tw(bg)==B->w) && (th(bg)==B->h) && (memcmp( &bq, &full, sizeof(full) ) || memcmp( &bd, &all, sizeof(all) )) ) {
      const int ti[2] = { tilt[0], tilt[1] };
      tilt[0] = tilt[1] = 0; recipes( bg, full, full, all ); i = exact();
      if( i==0 ) { tilt[0] = ti[0]; tilt[1] = ti[1]; }
    }
    if( i==0 ) {
      const Rect r = q, u = bq; if( f_tilt || tilted( bg, q, bd ) ) bq = q;
      if( (tilt[0] || tilt[1]) && (B->w*B->h<=65536) ) {     // in a small one that may be by chance
        const int ti[2] = { tilt[0], tilt[1] };
        tilt[0] = tilt[1] = 0; recipes( bg, u, r, bd ); i = exact();
        if( i==0 ) { tilt[0] = ti[0]; tilt[1] = ti[1]; }
      }
      if( i==0 ) recipes( bg, bq, q, bd );
    }
    if( (all_best<1e30) && memcmp( &all_M, &real.M, sizeof(all_M) ) ) { P.M = all_M; best = all_best; judge_both( P ); }
    ways();
    best = estimate_all( real );
    widths(); model(); choose();
    P = real;
    if( opt_v ) report();
  }
  void report( void ) const {
    show( P.M, real_best );
    if( P.f_fit>1 ) printf( "  as one of many hints" ); else printf( "  %s, widths %u,%u", P.f_fit ? "fitted" : "not fitted", P.lw[0], P.lw[1] );
    printf( "; %u ways tried\n", tried );
  }

  // Does it help at all?
  uint related( uint g, const Rect& q, const Rect& d ) {
    Pipe M; double none; memset( &M, 0, sizeof(M) );
    comps = key; none = estimate( M );
    M.mode = PIX_PIXEL; simplest( M ); M.turn = byte(g); M.filter = FLT_AREA;
    while( (M.shrink<3) && (q.x1-q.x0>=(d.x1-d.x0)*(2<<M.shrink)) && (q.y1-q.y0>=(d.y1-d.y0)*(2<<M.shrink)) ) M.shrink++;
    set_box( M, q, d ); best = 1e30; attempt( M );
    return best<none*0.95;
  }

  // The real thing, in bytes, for the last few.
  Params real; double real_best, last;  // (last: of what was judged last)
  // The best of each mode, by the models for what is well predicted
  struct Rival { Params P; double c; } rivals[4]; Map rival_map;
  void rival( const Params& Q, double c ) {
    Rival& r = rivals[Q.M.mode]; if( c>=r.c ) return;
    r.P = Q; r.c = c;
    if( Q.M.mode==PIX_FREE ) { rival_map.copy( *Q.M.map ); r.P.M.map = &rival_map; }
  }
  uint judge( const Params& Q ) {
    double c; Params T = Q;
    last = 1e30; CO.count(); NUM.init(); if( !code_params( T, *A, *B ) ) return 0;
    code_coefs( SA, *B, Q, m0, mn );
    last = c = double(CO.cost)/65536/8;
    if( opt_v>1 ) { printf( " *%s %u,%u", Q.f_fit ? " fitted" : "", Q.lw[0], Q.lw[1] ); show( Q.M, c ); }
    if( (Q.M.mode!=PIX_FREE) && (Q.M.warp==0) ) rival( Q, c );                  // (freely() does that for these)
    if( c>=real_best ) return 0;
    real = Q; real_best = c;
    if( Q.M.mode==PIX_FREE ) { real_map.copy( *Q.M.map ); real.M.map = &real_map; }
    return 1;
  }
  // Where the i-th of k parts of n MCU rows begins, spread over B
  uint part( uint i, uint k, uint n ) const { const uint m = uint( qword(B->mcuy)*(i*2+1)/k ); return m>n ? (m-n)/2 : 0; }
  // The same for something else than judge() does: three places.
  void judge_parts( const Params& Q ) {
    uint i; Params T = Q; const uint n = mn/3+1;
    last = 1e30; CO.count(); NUM.init(); if( !code_params( T, *A, *B ) ) return;
    for( i=0; i<3; i++ ) code_coefs( SA, *B, Q, part( i, 3, n ), n );
    last = double(CO.cost)/65536/8;
    if( opt_v>1 ) { printf( " **%s %u,%u", Q.f_fit ? " fitted" : "", Q.lw[0], Q.lw[1] ); show( Q.M, last ); }
  }
  // Or all of B, or if that is large of parts all over it.
  enum { PARTS = 4 };
  uint in_parts( void ) const {                              // rows of each, or 0
    enum { MOST = 12000 }; uint i,n,s=0;
    for( i=0; i<B->nc; i++ ) s += B->c[i].bw*B->c[i].v;
    n = MOST/s+1; return n>=B->mcuy ? 0 : n/PARTS+1;
  }
  // f_all: as if all of B were so.  What it takes to learn comes once, so it goes by the later parts.
  double judge_well( const Params& Q, uint f_all=0 ) {
    uint i; const uint n = in_parts(); Params T = Q; double first=0,rest=0;
    CO.count(); NUM.init(); if( !code_params( T, *A, *B ) ) return 1e30;
    if( n==0 ) code_coefs( SA, *B, Q, 0, B->mcuy );
    else for( i=0; i<PARTS; i++ ) { code_coefs( SA, *B, Q, part( i, PARTS, n ), n, 15, 0, 0, 0, (i>0)+(i+1<PARTS)*2 ); if( i==0 ) first = double(CO.cost); }
    if( n && f_all && (B->mcuy>n*PARTS) ) rest = (double(CO.cost)-first)/(n*(PARTS-1))*(B->mcuy-n*PARTS);
    return (double(CO.cost)+rest)/65536/8;
  }
  double judge_fits( Params& Q ) {                           // with the better one of the simple models
    Q.f_fit = 0; const double c = judge_well( Q, 1 ); Q.f_fit = 1; const double d = judge_well( Q, 1 );
    if( d<c ) return d;
    Q.f_fit = 0;
    return c;
  }
  void judge_both( const Params& _Q ) { Params Q = _Q; Q.f_fit = 0; judge( Q ); if( !exact() ) { Q.f_fit = 1; judge( Q ); } }

  // What gives the best result, if part q of A (turned by g) is part d of B; r is
  // what q would be to fit best.
  Rect nice[4];                         // where else the box may be
  static uint same_size( const Rect& q, const Rect& d ) { return (fabs( (q.x1-q.x0)/(d.x1-d.x0)-1 )<0.02) && (fabs( (q.y1-q.y0)/(d.y1-d.y0)-1 )<0.02); }
  void recipes( uint g, Rect q, const Rect& r, Rect d ) {
    Pipe M; uint i,j,n,s; Params top[4]; double c[4]; Rect t; double was;
    static const byte first[] = { FLT_AREA, FLT_LANCZOS3, FLT_CATROM, FLT_TRIANGLE, FLT_LINEAR };
    const double kx = (q.x1-q.x0)/(d.x1-d.x0), ky = (q.y1-q.y0)/(d.y1-d.y0), k = kx<ky ? kx : ky;
    memset( &M, 0, sizeof(M) ); M.turn = g; M.neg = f_four; M.black = black;
    const uint f_q = same_size( q, d ), f_r = same_size( r, d );
    if( f_q || f_r ) {
      // The same size: without a scaler, from whole pixels
      Rect o[4], e = d; n = 0;
      e.x0 = e.y0 = 0; e.x1 = B->w; e.y1 = B->h;
      for( i=0; i<4; i++ ) {
        const Rect& f = (f_q==0) || ((i&1) && f_r) ? r : q; if( (i&2) && (memcmp( &d, &e, sizeof(e) )==0) ) break;
        t.x0 = floor( f.x0+0.5 ); t.y0 = floor( f.y0+0.5 );
        if( i<2 ) { t.x0 -= d.x0; t.y0 -= d.y0; }                                // all of B, or what is between the bars
        t.x1 = t.x0+(i<2 ? e.x1 : d.x1-d.x0); t.y1 = t.y0+(i<2 ? e.y1 : d.y1-d.y0);
        o[i] = t; n++;
      }
      comps = 15; best = 1e30;
      M.mode = PIX_COEF; for( i=0; i<2; i++ ) { set_box( M, o[i], e ); attempt( M ); }
      judge_both( P ); if( exact() ) return;
      was = best; best = 1e30;
      M.mode = PIX_PIXEL; for( i=0; i<n; i++ ) { set_box( M, o[i], i<2 ? e : d ); attempt( M ); }
      details( 0 );
      judge_both( P ); if( exact() ) return;
      if( ((kx==1) && (ky==1)) || (was<best*0.7) ) return;
    }
    // The scaler, by the first component alone.
    for( n=1; (n<4) && (k>=(1<<n)*0.99); n++ );
    M.mode = PIX_PIXEL; simplest( M ); comps = key;
    // All of A, or its middle, cut at whole pixels or not?  That depends on where the bars
    // are, which is looked at after it.
    M.shrink = n-1;
    for( uint f_moved=0; f_moved<2; f_moved++ ) {
      const double W = tw(g), H = th(g), w = d.x1-d.x0, h = d.y1-d.y0, ra = W*h/(H*w);
      double oc = 1e30; Rect* o = nice; const Rect was_d = d;
      o[0] = q; o[1].x0 = o[1].y0 = 0; o[1].x1 = W; o[1].y1 = H; o[3] = o[2] = o[1];
      if( ra>1 ) { o[1].x0 = floor( (W-W/ra)/2 ); o[1].x1 = o[1].x0+floor( W/ra+0.5 ); o[2].x0 = (W-W/ra)/2; o[2].x1 = o[2].x0+W/ra; }
      else       { o[1].y0 = floor( (H-H*ra)/2 ); o[1].y1 = o[1].y0+floor( H*ra+0.5 ); o[2].y0 = (H-H*ra)/2; o[2].y1 = o[2].y0+H*ra; }
      if( fabs( ra-1 )*(w<h ? w : h)>1.5 ) o[3] = o[0];      // (the size of B is rounded)
      for( i=0; i<DIM(nice); i++ ) {
        for( j=0; (j<i) && memcmp( o+i, o+j, sizeof(Rect) ); j++ ); if( j<i ) continue;
        best = 1e30; all_filters( M, first, sizeof(first), o[i], d );
        if( best<oc*0.98 ) { oc = best; q = o[i]; }
      }
      if( f_moved ) break;
      // The bars exactly
      for( uint f_x=2; f_x-->0; ) {
        if( (f_x ? d.x0 : d.y0)<=0 ) continue;
        const Rect o = d; best = 1e30;
        for( i=0; i<9; i++ ) {
          Rect e = o; const int x = int(i%3), y = int(i/3);  // 0 first
          (f_x ? e.x0 : e.y0) += x==2 ? -1 : x; (f_x ? e.x1 : e.y1) += y==2 ? -1 : y;
          if( (e.x0<0) || (e.y0<0) || (e.x1>B->w) || (e.y1>B->h) ) continue;
          M.filter = FLT_AREA; set_box( M, q, e ); if( attempt( M ) ) d = e;
        }
      }
      if( memcmp( &d, &was_d, sizeof(d) )==0 ) break;
    }
    for( s=0; s<n; s++ ) { best = 1e30; M.shrink = s; all_filters( M, first, sizeof(first), q, d ); top[s] = P; c[s] = best; }
    // Is that all there is to it?
    was = 1e30; double swapped = 1e30;
    comps = 15;
    for( s=0; s<n; s++ ) {
      best = 1e30; Pipe N = top[s].M; N.planar = 0; attempt( N ); const double usual = best;
      for( j=0; j<=(f_down || f_up ? 1u : 0u); j++ ) for( N.neg=j ? 1 : M.neg,i=0; i<4; i++ ) { N.thumb = i&1 ? uint(TH_GAP) : 0; N.fine = i&2 ? 3 : 0; if( (i<2) || (g&4) ) attempt( N ); }
      if( f_four && !exact() ) { const Pipe T = N; N = P.M; N.neg = 0; attempt( N ); N = T; }
      if( !exact() ) {                                       // ImageMagick's
        N.fine = im_order( M, q, d ); N.dct = DCT_IFAST; N.thumb = TH_IM; attempt( N );
        N.filter = FLT_LANCZOS3; N.thumb = 0; attempt( N ); N.dct = DCT_ISLOW; attempt( N );
      }
      if( exact() || (best<usual*0.1) ) { details( 1 ); judge_both( P ); return; }
      if( best<was ) was = best;
      if( f_four || f_up ) continue;
      best = 1e30; P = top[s]; P.M.planar = 0; P.M.bgr = 1; attempt( P.M );
      if( exact() ) { judge_both( P ); return; }
      if( best<swapped ) swapped = best;
    }
    if( swapped<was*0.9 ) { M.planar = 0; M.bgr = 1; }
    comps = key;
    // Each scale to decode at gets its chance: they are much alike.  From the
    // smallest, which take the least time, so that the box is about right later.
    was = 1e30;
    for( t=r,s=n; s-->0; ) {
      best = 1e30; M.shrink = s;
      all_filters( M, 0, FLT_ALL, q, d ); all_filters( M, 0, FLT_ALL, t, d );
      if( best<was*1.2 ) {
        polish( s==n-1 ? 0.5 : 0.12, s==n-1 ? 0.1 : 0.05 ); t = box_of( P.M );
        all_filters( M, 0, FLT_ALL, t, d );
      }
      top[s] = P; c[s] = best; if( best<was ) was = best;
    }
    // With all components, and what else can be different
    comps = 15;
    for( was=1e30,s=n; s-->0; ) {
      P = top[s]; if( M.bgr==0 ) P.M.planar = 0;
      best = 1e30; attempt( P.M ); top[s] = P; c[s] = best; if( best<was ) was = best;
    }
    for( s=n; s-->0; ) {
      if( c[s]>was*1.1 ) continue;
      P = top[s]; best = c[s]; details( 1 ); again( q, d );
      if( exact() ) { judge_both( P ); return; }
      top[s] = P; c[s] = best; if( best<was ) was = best;
    }
    for( i=0; (i<2) && (i<n); i++ ) {
      for( s=0,j=1; j<n; j++ ) if( c[j]<c[s] ) s = j;
      P = top[s]; best = c[s]; c[s] = 1e30;
      polish( 0.12, 0.01 );
      comps = 15; best = estimate( P.M );
      snap( d ); details( 1 ); again( box_of( P.M ), d );
      judge_both( P );
      if( exact() ) break;
    }
  }

  // Without knowing how it is done: by measuring where each column and row is from
  // (jpgfit.inc).
  Plane bp[4]; Fit F,G; Params free_P;
  enum { NBEST = 5 };
  struct Offer { Params P; Map m; double c; } offers[NBEST];       // the best, best first
  // Components that are measured: 3 if there is chroma, which is taken together
  static uint alike( const Frame& F ) { return (F.nc>=3) && (F.c[1].h==F.c[2].h) && (F.c[1].v==F.c[2].v); }
  uint measured( void ) const { return k_nr==0 && (f_down || f_up || real.M.tint || alike( *A )) && alike( *B ) ? 3 : 1; }
  void freely( void ) {
    uint i,j,k,c,r; Pipe& M = free_P.M; double* o[2]; Fit::Axis* X = F.X;
    if( exact() || (real_best<100) || (real.M.mode==PIX_NONE) ) return;
    const Rect q = box_of( real.M );
    free_P = real; free_P.f_fit = 1;
    M.mode = PIX_FREE; M.planar = 1; M.shrink = 0; M.simple = M.filter = M.fine = M.thumb = M.bgr = M.neg = M.clip = M.cosited = M.dct = 0; M.early = M.tint!=0;
    if( real.M.mode==PIX_COEF ) M.black = black;
    default_box( *A, *B, M ); if( real.M.mode==PIX_PIXEL ) memcpy( M.dst, real.M.dst, sizeof(M.dst) );
    for( i=0; i<B->nc; i++ ) if( (B->maxh%B->c[i].h) || (B->maxv%B->c[i].v) ) return;
    const uint nc = measured();
    for( i=k_nr; i<k_nr+nc; i++ ) {                           // the parts of B
      Plane Q; Q.init(); decode_plane( *B, i, 8, Q ); bp[i].init();
      const uint rx = B->maxh/B->c[i].h, ry = B->maxv/B->c[i].v, x0 = cdiv( uint(M.dst[0]), rx ), y0 = cdiv( uint(M.dst[1]), ry );
      uint x1 = uint(M.dst[2])/rx, y1 = uint(M.dst[3])/ry; if( x1>Q.w ) x1 = Q.w; if( y1>Q.h ) y1 = Q.h;
      if( (x1<x0+4) || (y1<y0+4) ) { Q.done(); for( j=k_nr; j<i; j++ ) bp[j].done(); return; }
      bp[i].alloc( x1-x0, y1-y0 );
      for( j=y0; j<y1; j++ ) memcpy( bp[i].row(j-y0), Q.row(j)+x0, x1-x0 );
      Q.done();
    }
    const Params before = real; const double before_c = real_best; memset( offers, 0, sizeof(offers) ); for( i=0; i<NBEST; i++ ) offers[i].c = 1e30;
    // From A at each scale, by narrower and narrower filters.  Then a closer look at the best two.
    enum { TOP = 2 };
    struct State { double c, kk[2], *o[2]; uint shrink; Fit::Axis x[2]; } top[TOP+1], z; double u;
    memset( top, 0, sizeof(top) ); for( i=0; i<=TOP; i++ ) top[i].c = 1e30;
    const uint w = bp[k_nr].w, h = bp[k_nr].h;
    for( uint sh=0; sh<4; sh++ ) {
      const double sc = 1.0/(1u<<sh), kk[2] = { (q.x1-q.x0)/w*sc, (q.y1-q.y0)/h*sc };
      if( sh && ((kk[0]<1.4) || (kk[1]<1.4)) ) break;
      shrunk( sh );
      F.init( SA.get( M, 7 )+k_nr, bp+k_nr, 1 );
      for( i=0; i<2; i++ ) {
        o[i] = (double*)malloc( F.n[i]*sizeof(double) ); if( o[i]==0 ) out_of_memory();
        X[i].pitch = kk[i]; X[i].from = (i ? q.y0 : q.x0)*sc+kk[i]/2-0.5; X[i].line = 1;
        for( j=0; j<F.n[i]; j++ ) { X[i].at[j] = int(j); X[i].p[j] = X[i].from+X[i].pitch*j; F.info[i][j] = 1; }
        X[i].s = kk[i]/4<0.5 ? 0.5 : kk[i]/4;
        for( k=0; k<KN; k++ ) { const double t = fabs( int(k)-KH )*X[i].s/(kk[i]>1 ? kk[i] : 1); X[i].k[k] = t<1 ? 1-t : 0; }
      }
      double least = 1e30;
      for( c=0; c<6; c++ ) {
        for( r=0; r<3; r++ ) {
          for( i=0; i<2; i++ ) { F.side( i ); F.filter( i ); }
          for( i=0; i<2; i++ ) { F.side( i ); F.measure( i, 1 ); }
          for( i=0; i<2; i++ ) {
            double g = X[i].s/4; g = g<0.25 ? 0.25 : g>1 ? 1 : g;
            F.side( i );
            regrid( i, g ); F.place( i, kk[i]*0.75>1 ? kk[i]*0.75 : 1, o[i] ); F.filter( i );
          }
        }
        // This, or without steps
        State& t = top[TOP]; t.shrink = M.shrink; u = 0;
        for( i=0; i<2; i++ ) {
          t.kk[i] = kk[i]; F.keep( i, t.x[i], u, u );
          t.o[i] = (double*)realloc( t.o[i], F.n[i]*sizeof(double) ); if( t.o[i]==0 ) out_of_memory();
          memcpy( t.o[i], o[i], F.n[i]*sizeof(double) );
        }
        offer1( "free", 0 ); t.c = last;
        for( i=0; i<2; i++ ) {
          double* p = (double*)malloc( F.n[i]*sizeof(double) ); if( p==0 ) out_of_memory();
          for( j=0; j<F.n[i]; j++ ) p[j] = X[i].p[j]+o[i][j];
          F.make_line( i, p ); free(p);
        }
        for( j=0; j<2; j++ ) for( i=0; i<2; i++ ) { F.side( i ); F.filter( i ); }
        offer1( "lines", 0 ); if( last<t.c ) t.c = last;
        const double now = t.c; if( now<least ) least = now;
        for( i=0; i<2; i++ ) F.take( i, t.x[i] );
        for( i=TOP; i && (top[i].c<top[i-1].c); i-- ) { z = top[i]; top[i] = top[i-1]; top[i-1] = z; }
        if( ((X[0].s<=0.5) && (X[1].s<=0.5)) || (now>least*1.2) ) break;
        for( i=0; i<2; i++ ) {                               // the same filter
          double y[KN]; const double s = X[i].s/2<0.5 ? 0.5 : X[i].s/2;
          for( k=0; k<KN; k++ ) y[k] = Fit::tri( X[i].k, (int(k)-KH)*s/X[i].s );
          memcpy( X[i].k, y, sizeof(y) ); X[i].s = s;
        }
      }
      for( i=0; i<2; i++ ) free( o[i] );
      F.done();
    }
    for( r=0; r<TOP; r++ ) {
      if( top[r].c>=1e30 ) break;
      shrunk( top[r].shrink ); F.init( SA.get( M, 7 )+k_nr, bp+k_nr, 1 );
      for( i=0; i<2; i++ ) { F.take( i, top[r].x[i] ); for( j=0; j<F.n[i]; j++ ) F.info[i][j] = 1; }
      for( i=0; i<2; i++ ) { F.side( i ); F.measure( i, 1 ); }
      for( i=0; i<2; i++ ) { F.side( i ); F.place( i, top[r].kk[i]*0.75>1 ? top[r].kk[i]*0.75 : 1, o[i]=top[r].o[i] ); }
      variants( top[r].kk, o );
      F.done();
    }
    for( r=0; r<=TOP; r++ ) for( i=0; i<2; i++ ) { free( top[r].o[i] ); free( top[r].x[i].p ); free( top[r].x[i].at ); }
    for( i=k_nr; i<k_nr+nc; i++ ) bp[i].done();
    if( mn<B->mcuy ) {                                        // which is best for all of B?
      double b = judge_well( before ); real = before; real_best = before_c;
      for( i=0; i<NBEST; i++ ) {
        if( offers[i].c>=1e30 ) break;
        offers[i].P.M.map = &offers[i].m; const double d = judge_well( offers[i].P );
        if( opt_v>1 ) printf( "  %.1f: all %.1f\n", offers[i].c, d );
        rival( offers[i].P, d );
        if( d<b ) { b = d; real = offers[i].P; real_best = offers[i].c; real_map.copy( offers[i].m ); real.M.map = &real_map; }
      }
    } else if( offers[0].c<1e30 ) { offers[0].P.M.map = &offers[0].m; rival( offers[0].P, offers[0].c ); }
    for( i=0; i<NBEST; i++ ) offers[i].m.done();
  }
  // Each axis as a line, or on some grid.
  void variants( const double* kk, double** o ) {
    enum { MOST = 10, ALL = MOST*2+2 };                       // free, line, each grid, and with even steps
    uint i,j,k,m,r,best_v[2]; Fit::Axis v[2][ALL]; double bi[2][ALL], ss[2][ALL], g[MOST]; memset( v, 0, sizeof(v) );
    double* p = (double*)malloc( (F.n[0]+F.n[1])*sizeof(double) ); if( p==0 ) out_of_memory();
    for( i=0; i<2; i++ ) F.keep( i, v[i][0], bi[i][0], ss[i][0] );
    uint cnt[2];
    m = 0;                                                   // grids: most likely it is the same in both
    for( i=0; i<2; i++ ) {
      double h[4]; for( j=0; j<F.n[i]; j++ ) p[j] = v[i][0].p[j]+o[i][j];
      r = F.grids( i, p, 0.9, kk[i]*0.97>2 ? kk[i]*0.97 : 2, h, 3 );
      for( k=0; k<r; k++ ) { for( j=0; (j<m) && (fabs( g[j]/h[k]-1 )>5e-4); j++ ) {} if( j==m ) g[m++] = h[k]; }
    }
    for( k=1; (k<=8) && (k<kk[0]*0.9); k*=2 ) { for( j=0; (j<m) && (fabs( g[j]/k-1 )>5e-4); j++ ) {} if( j==m ) g[m++] = k; }
    for( i=0; i<2; i++ ) {
      for( r=0; r<2; r++ ) F.take( r, v[r][0] );
      F.side( i );
      for( j=0; j<F.n[i]; j++ ) p[j] = v[i][0].p[j]+o[i][j];
      F.make_line( i, p ); F.filter( i ); F.measure( i ); F.keep( i, v[i][1], bi[i][1], ss[i][1] );
      cnt[i] = 2;
      for( k=0; k<m; k++ ) for( uint e=0; e<2; e++ ) {
        F.take( i, v[i][0] ); F.on_grid( i, g[k], p );
        double* t = (double*)malloc( F.n[i]*sizeof(double) ); if( t==0 ) out_of_memory();
        for( r=0; r<3; r++ ) {
          F.place( i, kk[i]*0.75>1 ? kk[i]*0.75 : 1, t );
          if( e && r ) F.evenly( i ); else { for( j=0; j<F.n[i]; j++ ) t[j] += F.X[i].p[j]; F.straight( i, t ); }
          F.filter( i );
        }
        free(t);
        F.measure( i ); F.keep( i, v[i][cnt[i]], bi[i][cnt[i]], ss[i][cnt[i]] ); cnt[i]++;
      }
      for( best_v[i]=0,k=0; k<cnt[i]; k++ ) {
        if( opt_v>1 ) printf( "    axis %u, %s %.4f: left %.0f, steps %.0f, about %.0f\n", i, k==0 ? "free" : k==1 ? "line" : k&1 ? "even grid" : "grid", v[i][k].pitch, ss[i][k]/8, bi[i][k]/8, (bi[i][k]+ss[i][k])/8 );
        if( bi[i][k]+ss[i][k]<bi[i][best_v[i]]+ss[i][best_v[i]] ) best_v[i] = k;
      }
    }
    // The best two of each axis, that which is best for both, and with a line for one
    #define COST(i,k) (bi[i][k]+ss[i][k])
    uint second[2], did[8][2], nd=0;
    for( i=0; i<2; i++ ) for( second[i]=best_v[i]==0,k=0; k<cnt[i]; k++ ) if( (k!=best_v[i]) && (COST( i, k )<COST( i, second[i] )) ) second[i] = k;
    for( r=0; r<7; r++ ) {
      uint a = r&1 ? second[0] : best_v[0], b = r&2 ? second[1] : best_v[1];
      if( r==4 ) { for( a=1,k=1; (k<cnt[0]) && (k<cnt[1]); k++ ) if( COST( 0, k )+COST( 1, k )<COST( 0, a )+COST( 1, a ) ) a = k; b = a; }
      if( r==5 ) { a = 1; b = best_v[1]; }
      if( r==6 ) { a = best_v[0]; b = 1; }
      for( k=0; (k<nd) && ((did[k][0]!=a) || (did[k][1]!=b)); k++ );
      if( k<nd ) continue;
      did[nd][0] = a; did[nd++][1] = b;
      F.take( 0, v[0][a] ); F.take( 1, v[1][b] ); F.bits[0] = bi[0][a]; F.bits[1] = bi[1][b];
      for( j=0; j<2; j++ ) for( i=0; i<2; i++ ) {
        F.side( i ); F.filter( i ); if( j || F.X[i].line ) continue;
        const uint f_even = F.X[i].even; double* t = (double*)malloc( F.n[i]*sizeof(double) ); if( t==0 ) out_of_memory();
        F.place( i, kk[i]*0.75>1 ? kk[i]*0.75 : 1, t );
        if( f_even ) F.evenly( i ); else { for( k=0; k<F.n[i]; k++ ) t[k] += F.X[i].p[k]; if( (i ? b : a)>0 ) F.straight( i, t ); }
        free(t); F.filter( i );
      }
      offer( "variant" );
    }
    #undef COST
    for( i=0; i<2; i++ ) { F.take( i, v[i][0] ); for( k=0; k<cnt[i]; k++ ) { free( v[i][k].p ); free( v[i][k].at ); } }
    free(p);
  }

  // free_P from A at another scale
  void shrunk( uint s ) {
    int d[4]; Pipe& M = free_P.M;
    memcpy( d, M.dst, sizeof(d) ); M.shrink = s; default_box( *A, *B, M ); memcpy( M.dst, d, sizeof(d) );
  }
  // Places that are not on any grid yet, on one of pitch g.
  void regrid( uint i, double g ) {
    Fit::Axis& x = F.X[i]; uint q;
    for( q=0; q<F.n[i]; q++ ) x.at[q] = int( floor( x.p[q]/g+0.5 ) );
    x.pitch = g; x.from = 0;
  }
  void offer( const char* what ) {
    Fit::Axis& x = F.X[0]; Fit::Axis& y = F.X[1]; double k0[KN], k1[KN]; const double s1 = y.s; uint j;
    offer1( what, 0 );
    if( fabs( x.s/y.s-1 )>0.05 ) return;
    memcpy( k0, x.k, sizeof(k0) ); memcpy( k1, y.k, sizeof(k1) );
    y.s = x.s; for( j=0; j<3; j++ ) F.filter_both();
    offer1( what, 1 );
    memcpy( x.k, k0, sizeof(k0) ); memcpy( y.k, k1, sizeof(k1) ); y.s = s1;
  }
  void offer1( const char* what, uint same ) {
    const Pipe& M = free_P.M; uint i,j; const uint nc = measured();
    F.store( try_map ); free_P.M.map = &try_map; try_map.own = 0; try_map.same = same;
    if( opt_v>1 ) printf( "  %s: steps %.0f\n", what, (F.bits[0]+F.bits[1])/8 );
    if( nc==3 ) {                                            // the filter of chroma
      const Plane* src = SA.get( M, 7 ); const Comp &b = B->c[1]; const uint t = M.turn&4, ch = SA.part_h( M, 1 ), cv = SA.part_v( M, 1 );
      G.init( src+1, bp+1, 2 );
      for( i=0; i<2; i++ ) {
        const uint r = i ? B->maxv/b.v : B->maxh/b.h; Fit::Axis& x = G.X[i];
        const double k = double( i ? (t ? ch : cv) : t ? cv : ch )/(i ? (t ? A->maxh : A->maxv) : t ? A->maxv : A->maxh);
        const uint skip = uint(M.dst[i]), first = cdiv( skip, r );
        for( j=0; j<G.n[i]; j++ ) {
          double p = 0; uint l; for( l=0; l<r; l++ ) { uint z = (first+j)*r+l-skip; if( z>=try_map.n[i] ) z = try_map.n[i]-1; p += double( try_map.where( i, z ) )/FX; }
          x.p[j] = (p/r+0.5)*k-0.5;
        }
        x.s = F.X[i].s*k; if( x.s<0.5 ) x.s = 0.5;
        for( j=0; j<KN; j++ ) x.k[j] = Fit::tri( F.X[i].k, (int(j)-KH)*x.s/k/F.X[i].s );
      }
      for( j=0; j<2; j++ ) if( same ) G.filter_both(); else for( i=0; i<2; i++ ) { G.side( i ); G.filter( i ); }
      G.store_filter( try_map, 1 ); G.done();
      judge_offer(); try_map.own = 1;
    }
    judge_offer();
  }
  void judge_offer( void ) {
    uint i; Offer t;
    if( mn<B->mcuy ) judge_parts( free_P ); else judge( free_P );
    if( last>=offers[NBEST-1].c ) return;
    t = offers[NBEST-1]; t.P = free_P; t.c = last; t.m.copy( try_map );
    for( i=NBEST-1; i && (t.c<offers[i-1].c); i-- ) offers[i] = offers[i-1];
    offers[i] = t;
  }

  // Now that the rest is known, is it still this filter?
  void again( const Rect& q, const Rect& d ) {
    Pipe M,N; uint i,k; const Params was = P; const double c = best;
    if( exact() || (was.M.thumb==TH_IM) ) return;
    for( k=0; k<2; k++ ) {
      N = was.M; set_box( N, q, d, k );
      if( k && (memcmp( M.box, N.box, sizeof(M.box) )==0) ) break;
      M = N; P = was; comps = key; best = 1e30;
      if( (M.bgr==0) && f_plan && !M.tint ) N.planar = 1;
      for( i=0; i<FLT_ALL; i++ ) { N.filter = i; attempt( N ); }
      M.filter = P.M.filter;
      P = was; best = c; comps = 15; attempt( M );
      if( best<c ) break;
    }
    if( best<c ) details( 1 );
  }

  // ImageMagick begins with what saves more.
  static uint im_order( const Pipe& M, const Rect& q, const Rect& d ) {
    return (q.x1-q.x0)/(d.x1-d.x0)*(q.y1-q.y0)/(d.y1-d.y0)>3.77*(1<<(M.shrink*2)) ? 2 : 1;
  }

  // Each filter (of the list, or all), in each way that it may be used.
  void all_filters( Pipe M, const byte* list, uint n, const Rect& q, const Rect& d ) {
    uint i,j,w; Pipe N; const uint f_big = ((q.x1-q.x0)/(d.x1-d.x0)>=(4<<M.shrink)) || ((q.y1-q.y0)/(d.y1-d.y0)>=(4<<M.shrink));
    for( w=0; w<2; w++ ) {
      set_box( M, q, d, w );
      if( w && (memcmp( N.box, M.box, sizeof(M.box) )==0) ) break;
      N = M;
      for( i=0; i<n; i++ ) for( j=0; j<(M.turn&4 ? 4u : 2u); j++ ) {
        if( (j&1) && !f_big ) continue;
        N.filter = list ? list[i] : i; N.thumb = j&1 ? uint(TH_GAP) : 0; N.fine = j&2 ? 3 : 0; attempt( N );
      }
      if( list ) continue;
      N = M; N.dct = DCT_IFAST; N.thumb = TH_IM; attempt( N ); // ImageMagick's
      N.thumb = 0; N.fine = im_order( M, q, d );
      for( i=0; i<n; i++ ) { N.filter = i; attempt( N ); }
      N = M;
    }
  }

  // Is the box at whole pixels of A?
  void snap( const Rect& d ) {
    Pipe M = P.M; Rect q = box_of( M ), t; uint i,ok; int j; double c = best;
    q.x0 = floor( q.x0+0.5 ); q.y0 = floor( q.y0+0.5 ); q.x1 = floor( q.x1+0.5 ); q.y1 = floor( q.y1+0.5 );
    set_box( M, q, d ); if( !Predictor::valid( *A, *B, M ) ) return;
    Params was = P; best = 1e30; attempt( M ); M.clip = 1; attempt( M ); M.clip = P.M.clip;
    for( i=0; i<DIM(nice); i++ ) { set_box( M, nice[i], d ); if( attempt( M ) ) q = nice[i]; }
    for( ok=1; ok && !exact(); ) for( ok=0,i=0; i<4; i++ ) for( j=-1; j<=1; j+=2 ) {
      t = q; (i<2 ? i ? t.y0 : t.x0 : i==2 ? t.x1 : t.y1) += j;
      if( (t.x0<0) || (t.y0<0) || (t.x1>tw(M.turn)) || (t.y1>th(M.turn)) ) continue;
      set_box( M, t, d ); if( attempt( M ) ) { q = t; ok = 1; }
    }
    if( best>c+30 ) { P = was; best = c; }
    // or of what all of it was scaled to?
    q = box_of( P.M );
    if( (q.x0>0.01) || (q.y0>0.01) || (q.x1<tw(M.turn)-0.01) || (q.y1<th(M.turn)-0.01) ) {
      const double w = d.x1-d.x0, h = d.y1-d.y0, W = tw(M.turn), H = th(M.turn);
      double n[4] = { floor( W*w/(q.x1-q.x0)+0.5 ), floor( H*h/(q.y1-q.y0)+0.5 ), 0, 0 }, m[4];
      n[2] = floor( q.x0*n[0]/W+0.5 ); n[3] = floor( q.y0*n[1]/H+0.5 );
      const Params p = P; const double c1 = best; uint first = 1; best = 1e30;
      for( ok=1; ok && !exact(); ) for( ok=0,i=0; i<4; i++ ) for( j=first ? 0 : -1; j<=1; j+=2 ) {
        memcpy( m, n, sizeof(m) ); m[i] += j; first = 0;
        if( (m[2]<0) || (m[3]<0) || (m[2]+w>m[0]) || (m[3]+h>m[1]) ) { if( j==0 ) j = -3; continue; }
        t.x0 = m[2]*W/m[0]; t.x1 = (m[2]+w)*W/m[0]; t.y0 = m[3]*H/m[1]; t.y1 = (m[3]+h)*H/m[1];
        M = p.M; set_box( M, t, d ); if( attempt( M ) ) { memcpy( n, m, sizeof(n) ); ok = 1; }
        if( j==0 ) j = -3;
      }
      if( best>c1+30 ) { P = p; best = c1; }
    }
    M = P.M; default_box( *A, *B, M );
    if( memcmp( M.box, P.M.box, sizeof(M.box) ) ) { M = P.M; M.clip = 1; attempt( M ); }
  }

  // The small things.
  void details( uint f_scaled ) {
    uint i,j; Pipe M = P.M;
    for( i=0; i<3; i++ ) for( j=0; j<(f_scaled && (M.thumb!=TH_IM) ? 4u : 1u); j++ ) { M.dct = i; M.fine = j; attempt( M ); }
    if( exact() ) return;
    M = P.M; M.planar ^= 1; attempt( M );
    M = P.M; M.simple ^= 1; attempt( M );
    if( !f_four && !f_up ) { M = P.M; M.planar = 0; M.bgr = 1; attempt( M ); }
    for( i=0; f_up && (i<BL_ALL); i++ ) { M = P.M; M.black = i; attempt( M ); }
    for( i=0; (f_four || f_down || f_up) && (i<(f_four ? 2u : 3u)); i++ ) { M = P.M; M.planar = 0; M.neg = i; attempt( M ); }
    for( i=1; i<3; i++ ) { M = P.M; M.cosited = i; attempt( M ); }
    for( i=0; i<3; i++ ) { M = P.M; M.dct = i; attempt( M ); }
  }

  // Move the box as long as that helps, by from this to that part of a pixel of B.
  void polish( double s, double end ) {
    Pipe M; uint i; double e; int k,j;
    if( exact() ) return;
    const uint pl = P.M.planar; if( (P.M.bgr==0) && f_plan && !P.M.tint ) P.M.planar = 1;
    comps = key; best = estimate( P.M );
    const double kx = double(P.M.box[2]-P.M.box[0])/(P.M.dst[2]-P.M.dst[0])/FX, ky = double(P.M.box[3]-P.M.box[1])/(P.M.dst[3]-P.M.dst[1])/FX;
    for( ; s>end; s/=2 ) for( i=0; i<6; i++ ) for( j=-1; j<=1; j+=2 ) for( k=0; k<8; k++ ) {
      M = P.M; e = s*j;
      const int dx = fx6( e*kx ), dy = fx6( e*ky );
      switch( i ) {
      case 0: M.box[0] += dx; M.box[2] += dx; break;
      case 1: M.box[1] += dy; M.box[3] += dy; break;
      case 2: M.box[0] += dx; break;
      case 3: M.box[2] += dx; break;
      case 4: M.box[1] += dy; break;
      case 5: M.box[3] += dy; break;
      }
      if( (i==0) || (i==2) || (i==3) ? dx==0 : dy==0 ) break;
      if( !attempt( M ) ) break;
    }
    P.M.planar = pl;
  }

  // What gives the rows that were looked at exactly need not do so with all of B: another one
  // may round differently in a few places only, or have something else in the bars.
  void everywhere( void ) {
    enum { MOST = 16, LEAST = 8 }; Params Q = real; Pipe T[MOST]; uint i,j,n=0; double c,d;            // (that is all exact, and its parameters)
    if( (mn>=B->mcuy) || (real.M.mode!=PIX_PIXEL) || real.M.warp ) return;
    comps = 15; if( (estimate( real.M )>near) || ((c = judge_well( real, 1 ))<=LEAST) ) return;
    if( f_four || f_down || f_up ) for( i=0; i<3; i++ ) { T[n] = real.M; T[n].planar = 0; T[n].neg = i; if( i!=real.M.neg ) n++; }
    for( i=0; (i<n_seen) && (n<MOST); i++ ) if( (seen[i].comps==15) && (seen[i].c<=near) && (seen[i].M.mode==PIX_PIXEL) ) {
      for( j=0; (j<n) && memcmp( T+j, &seen[i].M, sizeof(Pipe) ); j++ );
      if( (j==n) && memcmp( &real.M, &seen[i].M, sizeof(Pipe) ) ) T[n++] = seen[i].M;
    }
    for( i=0; i<n; i++ ) {
      Q.M = T[i]; if( !Predictor::valid( *A, *B, Q.M ) || (estimate( Q.M )>near) ) continue;
      d = judge_well( Q, 1 ); if( opt_v>1 ) { printf( "  with all of it, was %.1f:", c ); show( Q.M, d ); }
      if( d<c ) { c = d; real = Q; judge( Q ); real_best = last; if( c<=LEAST ) break; }
    }
  }

  void widths( void ) {
    Params Q; uint i; int j; byte was[64][64];               // (a second time is no better)
    #define TRY ((Q.lw[0]<64) && (Q.lw[1]<64) && (was[Q.lw[0]][Q.lw[1]]++==0) && judge( Q ))
    memset( was, 0, sizeof(was) );                           // (not real's: freely() may have judged that otherwise)
    if( exact() && (real.f_fit==0) && (real.M.mode!=PIX_NONE) ) return;
    for( i=0; i<B->nc && i<2; i++ ) for( j=4; j; j/=2 ) {
      Q = real; Q.lw[i] += uint(j); if( (Q.lw[i]<63) && TRY ) { j *= 2; continue; }
      Q = real; if( Q.lw[i]>=uint(j) ) { Q.lw[i] -= uint(j); if( TRY ) j *= 2; }
    }
    #undef TRY
  }

  // The model for what is badly predicted, if there is something to gain, and enough to
  // learn from.
  uint f_other( void ) const {          // may CoefModel2 be better?
    uint i,s=0; for( i=0; i<B->nc; i++ ) s += B->c[i].bw*B->c[i].v;
    return f_new && (s*B->mcuy>=1000) && (real_best*8>=double(s)*mn);
  }
  void model( void ) {
    Params Q = real; uint i; if( !f_other() ) return;
    const double was = judge_well( real, 1 ), sure = in_parts() ? 0.998 : 1; double c = 1e30,d,least = 1e30; Params T;    // (less is chance)
    for( i=0; i<PIX_FREE; i++ ) if( rivals[i].c<least ) least = rivals[i].c;            // (that of PIX_FREE is of other parts)
    for( i=0; i<=DIM(rivals); i++ ) {                        // what is best with one model need not be with the other
      if( i ) {
        const Rival& r = rivals[i-1]; T = r.P;
        if( (r.c>=1e30) || ((i-1<PIX_FREE) && (r.c>least*1.5)) || ((T.M.mode==real.M.mode) && (real.M.warp==0)) ) continue;
      } else T = real;
      T.f_fit = 2; T.lw[0] = T.lw[1] = LW_DEF; d = judge_well( T, 1 );
      if( opt_v>1 ) { printf( "  the other model, was %.1f:", was ); show( T.M, d ); }
      if( i ) d /= sure;
      if( d<c ) { c = d; Q = T; }
    }
    if( c<was ) {
      real = Q; real_best *= c/was;
      if( Q.M.map==&rival_map ) { real_map.copy( rival_map ); real.M.map = &real_map; }
    }
  }

  // --- Not the same all over it: paper that was not flat, a lens, a hand that moved.

  // B as M predicts it, grey and 1/(1<<s) of its size
  float* predicted( const Pipe& M, uint s, uint& w, uint& h ) {
    const Comp& C = B->c[0]; const uint n = 8>>s; uint m,x,y,i,j,k; word one[64]; short t[64]; byte o[64]; for( k=0; k<64; k++ ) one[k] = 1;
    w = cdiv( B->w, 1u<<s ); h = cdiv( B->h, 1u<<s ); float* p = (float*)calloc( size_t(w)*h, sizeof(float) ); if( p==0 ) out_of_memory();
    for( m=0; m<B->mcuy; m+=R.band ) {
      R.run( M, m, 1 ); if( R.ok[0]==0 ) break;
      for( y=m*C.v; (y<(m+R.band)*C.v) && (y<C.h8); y++ ) for( x=0; x<C.w8; x++ ) {
        const int* r = R.block( 0, x, y );
        for( k=0; k<64; k++ ) { const int v = shr( r[k]*(C.q[k] ? C.q[k] : 1)+PF1/2, PF ); t[k] = short( v<-8192 ? -8192 : v>8191 ? 8191 : v ); }
        idct( t, one, n, o, n );
        for( j=0; (j<n) && (y*n+j<h); j++ ) for( i=0; (i<n) && (x*n+i<w); i++ ) p[size_t(y*n+j)*w+x*n+i] = o[j*n+i];
      }
    }
    return p;
  }
  // Tries fields for Q, few points first; c0: without; best_c is what the best takes,
  // which is left in real.  Returns what the best of these takes.  With f_on it makes
  // that of real better.
  double bend( const Params& Q, double c0, double& best_c, double sigma, uint f_on=0 ) {
    enum { MOST = 1000000, LEAST = 16 }; Bender D; Plane P; uint s,w,h,i,j,step,k=0,worse=0,nx=0,ny=0,at=0; double *v=0,c,mine=1e30,was=0; Params T = Q; Warp W; const uint side = B->w>B->h ? B->w : B->h;
    for( s=0; (s<3) && (size_t(B->w>>s)*(B->h>>s)>MOST); s++ );
    T.M.warp = 0; T.M.warp_id = 0; float* a = predicted( T.M, s, w, h );
    P.init(); decode_plane( *B, 0, 8>>s, P ); float* b = (float*)malloc( size_t(w)*h*sizeof(float) ); if( b==0 ) out_of_memory();
    for( i=0; i<w*h; i++ ) b[i] = P.p[i];
    P.done(); D.init( a, b, w, h, 1u<<s, Q.M.dst ); W.init();
    static const byte rad[] = { 12,6,3,2,1,0 };
    for( step=LEAST; step*3<side; step*=2 );
    if( f_on ) {
      const Warp& X = real_warp; nx = X.nx; ny = X.ny; step = at = X.step;
      v = (double*)malloc( size_t(X.n())*2*sizeof(double) ); if( v==0 ) out_of_memory();
      for( i=0; i<X.n()*2; i++ ) v[i] = double(X.v[i])/(1<<WVB);
    }
    for( ; !D.small(); step/=2 ) {
      W.size( B->w, B->h, step );
      if( v==0 ) {
        const size_t n = size_t(W.n())*2; double least = 1e30, *o = (double*)calloc( n*2, sizeof(double) ); v = o+n; if( o==0 ) out_of_memory();
        D.refine( v, W.nx, W.ny, step, 0, 1, sigma ); was = D.left; memset( v, 0, n*sizeof(double) );
        if( opt_v>1 ) printf( "  not bent: left %.3f\n", was );
        for( j=0; j<DIM(rad); j+=3 ) {                       // large displacements may be seen in blurred images only, or there is nothing right to see in them
          memset( o, 0, n*sizeof(double) );
          for( i=j; i<DIM(rad); i++ ) D.refine( o, W.nx, W.ny, step, rad[i], 2, sigma );
          D.refine( o, W.nx, W.ny, step, 0, 1, sigma );
          if( opt_v>1 ) printf( "  bent, from %u: left %.3f\n", rad[j], D.left );
          if( D.left<least ) { least = D.left; memcpy( v, o, n*sizeof(double) ); }
        }
        memcpy( o, v, n*sizeof(double) ); v = o;
      } else {
        double* o = Bender::resampled( v, nx, ny, at, W.nx, W.ny, step ); free(v); v = o;
        if( !f_on ) D.refine( v, W.nx, W.ny, step, 3, 2, sigma );
        D.refine( v, W.nx, W.ny, step, 1, 2, sigma ); D.refine( v, W.nx, W.ny, step, 0, 4, sigma );
      }
      nx = W.nx; ny = W.ny; at = step;
      Bender::rounded( v, W ); T.M.warp = &W; T.M.warp_id = ++warp_id; c = judge_well( T, 1 );
      if( opt_v>1 ) { int most=0; for( i=0; i<W.n()*2; i++ ) if( absi( W.v[i] )>most ) most = absi( W.v[i] ); printf( "  %ux%u points, %u apart, up to %.2f: left %.3f; %.1f, best %.1f\n", nx, ny, step, double(most)/(1<<WVB), D.left, c, best_c ); }
      if( c<best_c ) { best_c = c; real_warp.copy( W ); real = T; real.M.warp = &real_warp; }
      if( !f_on ) { Warp X; X.init(); X.copy( W ); bent.add( X ); bent_c.add( c ); }
      if( c<mine ) { mine = c; worse = 0; } else if( worse++ ) break;
      k++; if( !f_on && ((mine>c0*1.2) || ((mine>=c0) && ((k>2) || ((k>1) && (D.left>was-0.003))))) ) break;    // it is not that
      if( f_on || (step<=LEAST) ) break;
    }
    free(v); W.done(); D.done();
    return mine;
  }
  // P with whatever is better now, but for the box
  void refilter( void ) {
    const Pipe was = P.M; Pipe M; uint pl,s,f; double kx = double(was.box[2]-was.box[0])*(1<<was.shrink)/(was.dst[2]-was.dst[0])/FX, ky = double(was.box[3]-was.box[1])*(1<<was.shrink)/(was.dst[3]-was.dst[1])/FX;
    const Rect q = box_of( was ); Rect d; d.x0 = was.dst[0]; d.y0 = was.dst[1]; d.x1 = was.dst[2]; d.y1 = was.dst[3]; tilt[0] = was.tilt[0]; tilt[1] = was.tilt[1];
    comps = 15; best = 1e30; attempt( was );
    for( pl=0; pl<2; pl++ ) for( s=0; s<4; s++ ) {
      if( s && ((kx<(1<<s)*0.99) || (ky<(1<<s)*0.99)) ) break;
      M = was; M.planar = pl; M.shrink = s; M.thumb = 0; M.clip = 0; M.fine = was.thumb ? 0 : was.fine; set_box( M, q, d );
      for( f=0; f<FLT_ALL; f++ ) { M.filter = f; attempt( M ); }
    }
    M = P.M; M.clip ^= 1; attempt( M );
    details( 1 );
  }
  void warped( void ) {
    if( exact() || ((real.M.mode!=PIX_PIXEL) && (real.M.mode!=PIX_FREE)) ) return;
    if( (B->c[0].h!=B->maxh) || (B->c[0].v!=B->maxv) ) return;        // (bend() looks at that component as if it were all of B)
    static const double sigma[2] = { 0.3, 0.05 }; uint i,j,n; Params Q = real; const double c0 = judge_well( real, 1 ); double c = c0*0.997,d,e;       // (less is chance)
    d = bend( Q, c0, c, sigma[0] );
    // As if by a scaler that is known, too: the grid that was measured may be so because it is bent
    if( (Q.M.mode==PIX_FREE) && (all_best<1e30) ) { Params T = Q; T.M = all_M; T.f_fit = 1; e = bend( T, c0, c, sigma[0] ); if( e<d ) { d = e; Q = T; } }
    if( d<c0*1.01 ) bend( Q, c0, c, sigma[1] );
    if( real.M.warp ) {
      // What the filter was can be seen only now
      Q = real; e = c;
      if( Q.M.mode!=PIX_FREE ) {
        P = Q; refilter(); Q.M = P.M; d = judge_fits( Q );
        if( opt_v>1 ) printf( "  bent: %.1f -> %.1f, with another filter %.1f\n", c0, c, d );
        if( d<c ) { real = Q; c = d; }
      }
      // With that another of the fields may be better, and it can be told better how it is bent
      for( Q=real,n=0; n<2; n++ ) {
        for( j=~0u,i=0; i<bent_c.n; i++ ) if( (bent_c.p[i]!=e) && (bent_c.p[i]<e*1.05) && ((j==~0u) || (bent_c.p[i]<bent_c.p[j])) ) j = i;
        if( j==~0u ) break;
        Q.M.warp = &bent.p[j]; Q.M.warp_id = ++warp_id; bent_c.p[j] = 1e30; d = judge_well( Q, 1 );
        if( opt_v>1 ) printf( "  %ux%u points: %.1f, best %.1f\n", bent.p[j].nx, bent.p[j].ny, d, c );
        if( d<c ) { c = d; real_warp.copy( bent.p[j] ); real = Q; real.M.warp = &real_warp; }
      }
      for( i=0; i<2; i++ ) { Q = real; bend( Q, c0, c, sigma[i], 1 ); }
    }
    for( i=0; i<bent.n; i++ ) bent.p[i].done();
    bent.done(); bent_c.done();
  }

  // --- The colours were changed.

  enum { FINE = 20, LOOK_AT = 4000000 };                     // what is usual; pixels
  // With as many points as T has, how exact should they be?  Q is with that then; returns
  // what it takes.  d: what the points are.  It is not looked for if it takes more than most.
  double rounded( Tint& T, const double* d, Params& Q, uint fine, double most ) {
    const double dead = 0.45; double c[32],least=1e30; uint i,best_f=fine,f; int j,k; for( i=0; i<32; i++ ) c[i] = 0;
    #define AT(f) { T.fine = (f); CO.count(); code_points( T, B->f_ycck, d, dead ); Q.M.tint_id = ++tint_id; c[f] = judge_well( Q, 1 ); if( c[f]<least ) { least = c[f]; best_f = (f); } }
    Q.M.tint = &T; AT( fine )
    { Q.f_fit ^= 1; const double e = judge_well( Q, 1 ); if( e<least ) c[fine] = least = e; else Q.f_fit ^= 1; }
    if( least>most ) return least;
    for( j=2; j>=1; j-- ) for( ;; ) {                        // by two, then by one
      const uint was = best_f;
      for( k=-1; k<=1; k+=2 ) { const int g = int(was)+k*j; if( (g<0) || (g>31) || (c[g]!=0) ) continue; f = uint(g); AT( f ) if( best_f!=was ) break; }
      if( best_f==was ) break;
    }
    #undef AT
    T.fine = best_f; CO.count(); code_points( T, B->f_ycck, d, dead ); Q.M.tint_id = ++tint_id;
    return least;
  }
  // The Tint for Q, from so many points on, with C for where colours are; L and l is what to
  // begin with, if there is something.  c0: what it takes without that; if this is better it
  // is in Q then, and in l what its points are, not rounded.  Returns what it takes.  far: from
  // what on it is not worth a closer look.
  double tint( Params& Q, const Pipe& C, const Tint* L, double*& l, uint from, uint to, double c0, size_t most, double far=1e30 ) {
    Tinter D; uint i,lev,worse=0,fine=L ? L->fine : uint(FINE); double *got=0,*now=0; Params X = Q;
    D.init( A, B, &R, Q.M, C, most, &tint_id ); if( L ) { now = (double*)malloc( size_t(L->size)*4*sizeof(double) ); if( now==0 ) out_of_memory(); memcpy( now, l, size_t(L->size)*4*sizeof(double) ); }
    for( lev=from; lev<=to; lev++ ) {
      Tint* t = D.next( L, now, lev, L ? L->base : black ); const size_t n = size_t(t->size)*4; tints.add( t ); const double left = D.steps( L==0 );
      free(now); now = (double*)malloc( n*sizeof(double) ); if( now==0 ) out_of_memory(); memcpy( now, D.d, n*sizeof(double) );
      const double c = rounded( *t, now, X, fine, far ); fine = t->fine; L = t;
      if( opt_v>1 ) { uint k=0; for( i=0; i<t->size; i++ ) k += t->u[i]>0; printf( "  colours: %u points each way, %u of %u, fine %u: left %.0f; %.1f, best %.1f\n", (1u<<lev)+1, k, t->size, fine, left, c, c0 ); }
      if( c<c0 ) { c0 = c; Q = X; free(got); got = (double*)malloc( n*sizeof(double) ); if( got==0 ) out_of_memory(); memcpy( got, now, n*sizeof(double) ); worse = 0; }
      else if( worse++ ) break;
    }
    free(now); D.done(); if( got ) { free(l); l = got; }
    return c0;
  }
  double* tint_d;                       // of the Tint of real, not rounded
  Pipe tint_C;                          // where its colours are
  // What real takes with one, of 1; 1 if that is not less than most, and there is none then; 2 if
  // nowhere near.
  double tinted( double most ) {
    Params Q = real; Pipe C; double c; const uint to = Tint::most( A->nc ); uint f_scaled = 0;
    if( exact() || real.M.tint || (real.M.mode==PIX_NONE) || (A->nc==2) || (B->nc==2) ) return 1;
    if( Q.M.mode==PIX_COEF ) { if( rivals[PIX_PIXEL].c>=1e30 ) return 1; Q = rivals[PIX_PIXEL].P; }
    comps = 15; const double c0 = in_parts() ? real_well() : judge_well( real, 1 ); if( c0<200 ) return 2;        // (it takes a while for large ones)
    Q.M.neg = 0; Q.M.bgr = 0; Q.M.dct = 0; if( Q.f_fit>1 ) Q.f_fit = 1; Q.M.early = Q.M.planar = Q.M.mode==PIX_FREE;
    if( opt_v>1 ) printf( "  colours as they are: %.1f\n", c0 );
    if( Q.M.mode==PIX_PIXEL ) { C = Q.M; f_scaled = (Q.M.box[2]-Q.M.box[0]!=(Q.M.dst[2]-Q.M.dst[0])*FX) || (Q.M.box[3]-Q.M.box[1]!=(Q.M.dst[3]-Q.M.dst[1])*FX) || Q.M.shrink; }
    else { if( rivals[PIX_PIXEL].c>=1e30 ) return 1; C = rivals[PIX_PIXEL].P.M; C.planar = C.neg = C.bgr = C.dct = 0; C.warp = Q.M.warp; C.warp_id = Q.M.warp_id; }
    c = tint( Q, C, 0, tint_d, 1, 2, 1e30, LOOK_AT/8, c0*1.3 ); if( c>c0*(f_scaled || Q.M.warp || (Q.M.mode==PIX_FREE) ? 1.05 : 0.98) ) return 2;
    c = tint( Q, C, Q.M.tint, tint_d, Q.M.tint->lev, f_scaled && (to>3) ? 3 : to, c, f_scaled ? LOOK_AT/4 : LOOK_AT );
    if( c>c0*most ) return 1;
    if( f_scaled ) {                                         // was that the right way to scale it?
      const Params was = Q; Rect d; d.x0 = Q.M.dst[0]; d.y0 = Q.M.dst[1]; d.x1 = Q.M.dst[2]; d.y1 = Q.M.dst[3]; const Rect q = box_of( Q.M ); uint s; tilt[0] = Q.M.tilt[0]; tilt[1] = Q.M.tilt[1];
      const double kx = (q.x1-q.x0)/(d.x1-d.x0), ky = (q.y1-q.y0)/(d.y1-d.y0);
      P = Q; best = 1e30; attempt( Q.M ); const double e0 = best;
      for( uint e=0; e<2; e++ ) {
        Pipe M = P.M; M.early = M.planar = e ? 1-P.M.early : P.M.early; if( e ) { attempt( M ); continue; }
        for( s=0; (s<4) && ((s==0) || ((kx>=(1<<s)*0.99) && (ky>=(1<<s)*0.99))); s++ ) { M.shrink = s; all_filters( M, 0, FLT_ALL, q, d ); }
        polish( 0.25, 0.01 ); comps = 15; best = estimate( P.M ); snap( d ); details( 1 );
      }
      if( opt_v>1 ) { printf( "  colours, scaled (was %.1f):", e0/8 ); show( P.M, best/8 ); }
      Q.M = P.M; const Tint* L = was.M.tint; const double e = tint( Q, Q.M, L, tint_d, L->lev, to, c, LOOK_AT );
      if( e<c ) { c = e; C = Q.M; } else Q = was;
    }
    set_tinted( Q, C ); if( Q.M.mode==PIX_PIXEL ) { all_M = Q.M; all_best = best = estimate_all( Q ); }
    return c/c0;
  }
  void set_tinted( const Params& Q, const Pipe& C ) { tint_C = C; real = Q; judge( Q ); real = Q; real_best = last; }
  // The decoder finds out which points are needed, by what it knows: if that is not the same as
  // when it was found it has to be done again.  Or else if it is better now: it need not be.
  void retinted( void ) {
    if( (real.M.tint==0) || (memcmp( &real.M, &tint_C, sizeof(Pipe) )==0) ) return;
    const Tint* L = real.M.tint; Tint t; t.init(); t.make( A->nc, B->nc, L->lev ); t.base = L->base; R.census( real.M, t );
    const double c0 = memcmp( t.u, L->u, L->size*sizeof(L->u[0]) )==0 ? judge_well( real, 1 ) : 1e30; t.done(); Params Q = real; if( Q.f_fit>1 ) Q.f_fit = 1; Pipe C = tint_C; if( Q.M.mode==PIX_PIXEL ) C = Q.M; else { C.warp = Q.M.warp; C.warp_id = Q.M.warp_id; }
    if( tint( Q, C, L, tint_d, L->lev, L->lev, c0, LOOK_AT )<c0 ) set_tinted( Q, C );
  }

  // Colours that were changed are found before anything that is measured: there is little to
  // measure as long as they are wrong.  But if that is not much, it may be for something else
  // that is not found yet that they look so: then it is done without that, too, and they come last.
  struct Way { Params real,P; double real_best,all_best,best; Pipe all_M,tint_C; int tilt[2]; Rival rivals[4]; Map rival_map,real_map; Warp real_warp; double* tint_d; };
  void leave( Way& W ) {
    W.real = real; W.P = P; W.real_best = real_best; W.all_best = all_best; W.best = best; W.all_M = all_M; W.tint_C = tint_C; memcpy( W.tilt, tilt, sizeof(tilt) ); memcpy( W.rivals, rivals, sizeof(rivals) );
    W.rival_map = rival_map; W.real_map = real_map; W.real_warp = real_warp; W.tint_d = tint_d; rival_map.init(); real_map.init(); real_warp.init(); tint_d = 0;
  }
  void enter( const Way& W ) {
    rival_map.done(); real_map.done(); real_warp.done(); free( tint_d );
    real = W.real; P = W.P; real_best = W.real_best; all_best = W.all_best; best = W.best; all_M = W.all_M; tint_C = W.tint_C; memcpy( tilt, W.tilt, sizeof(tilt) ); memcpy( rivals, W.rivals, sizeof(rivals) );
    rival_map = W.rival_map; real_map = W.real_map; real_warp = W.real_warp; tint_d = W.tint_d;
  }
  void rest( void ) { freely(); warped(); everywhere(); retinted(); }
  // With the better one of the models, about
  double real_well( void ) {
    const double c = judge_well( real, 1 ); if( !f_other() ) return c;
    Params Q = real; Q.f_fit = 2; Q.lw[0] = Q.lw[1] = LW_DEF; const double d = judge_well( Q, 1 ); return d<c ? d : c;
  }
  void ways( void ) {
    Way was,one; leave( was ); enter( was );
    const double e = tinted( 0.97 ); rest(); if( (e<0.6) || (e>1) ) return;
    double c=1e30,d,f=1e30; if( e<1 ) { c = real_well(); leave( one ); enter( was ); rest(); }
    d = real_well(); const Params Q = real; const double q = real_best; if( (memcmp( &Q.M, &was.real.M, sizeof(Pipe) ) || (Q.own!=was.real.own)) && (tinted( 0.99 )<1) ) f = real_well();
    if( opt_v>1 ) printf( "  colours first: %.1f; not at all: %.1f; last: %.1f\n", c, d, f );
    if( (c<d) && (c<f) ) { enter( one ); return; }
    if( d<=f ) { real = Q; real_best = q; }
    if( e<1 ) { one.rival_map.done(); one.real_map.done(); one.real_warp.done(); free( one.tint_d ); }
  }

  // --- MCUs that are not from A: text on it, something else in its place.

  double all_of( const Params& Q, Costs* E=0 ) {             // in bytes
    Params T = Q; CO.count(); NUM.init(); if( !code_params( T, *A, *B ) ) return 1e30;
    code_coefs( SA, *B, Q, 0, B->mcuy, 15, 0, 0, E );
    return double(CO.cost)/65536/8;
  }
  // By how much there is to be coded, for which A seems to tell less than nothing
  static double bits_of( double e ) { return e<=0 ? 0 : 1+2*log2( 1+e ); }
  void misfits( const Pipe& M, float* g ) {                  // in bits, for each MCU
    uint i,k,m,x,y; memset( g, 0, B->mcux*B->mcuy*sizeof(float) );
    for( m=0; m<B->mcuy; m+=R.band ) {
      R.run( M, m, 15 );
      for( i=0; i<B->nc; i++ ) {
        const Comp& C = B->c[i]; if( R.ok[i]==0 ) continue;
        for( y=m*C.v; (y<(m+R.band)*C.v) && (y<C.h8); y++ ) for( x=0; x<C.w8; x++ ) {
          const short* p = C.p+(size_t(y)*C.bw+x)*64; const int* r = R.block( i, x, y ); double s=0;
          for( k=0; k<64; k++ ) s += bits_of( fabs( p[k]-double(r[k])/PF1 )-0.5 )-bits_of( absi( p[k]-(k ? 0 : x ? p[-64] : y ? p[-int(C.bw)*64] : 0) )-0.5 );
          g[y/C.v*B->mcux+x/C.h] += float(s);
        }
      }
    }
  }
  // Of a large image, where there is most of that.  Returns from which g on it is right,
  // or 0 if it is of no use.
  float misfits_from( const float* g, uint rows ) {
    struct One { float g,d; static int by_g( const void* a, const void* b ) { const float x = ((const One*)a)->g, y = ((const One*)b)->g; return x>y ? -1 : x<y; } };
    const uint w = B->mcux, n = w*B->mcuy; uint i,m=0; double s=0,most=0; float r=0; Params Q = real; Costs E; Vec<One> L; One z;
    double* c = (double*)calloc( B->mcuy, sizeof(double) ); byte* p = (byte*)malloc( n ); if( !c || !p ) out_of_memory();
    for( i=0; i<n; i++ ) { p[i] = g[i]>4; if( p[i] ) c[i/w] += g[i]; }
    for( i=0; i<B->mcuy; i++ ) { s += c[i]; if( i>=rows ) s -= c[i-rows]; if( (i+1>=rows) && (s>most) ) { most = s; m = i+1-rows; } }
    if( most>0 ) {
      Q.own = p; E.init( n ); CO.count(); code_coefs( SA, *B, Q, m, rows, 15, 0, 0, &E );
      for( s=0,L.init(),i=m*w; i<(m+rows)*w; i++ ) { s += E.a[i]; if( p[i] ) { z.g = g[i]; z.d = E.a[i]-E.b[i]-3; L.add( z ); } }
      if( L.n ) qsort( L.p, L.n, sizeof(One), One::by_g );
      const double all = s; most = all*0.005; for( s=0,i=0; i<L.n; i++ ) { s += L.p[i].d; if( s>most ) { most = s; r = L.p[i].g; } }
      L.done(); E.done();
      if( r>0 ) {                                            // (the first model costs more if it does not learn from these)
        for( i=0; i<n; i++ ) p[i] = g[i]>=r;
        CO.count(); code_coefs( SA, *B, Q, m, rows ); const double c1 = double(CO.cost)/65536/8;
        CO.count(); code_coefs( SA, *B, real, m, rows ); const double c0 = double(CO.cost)/65536/8;
        if( opt_v>1 ) printf( "  MCUs not from file1, rows %u-%u, those from %.1f on: %.1f, was %.1f\n", m, m+rows, r, c1, c0 );
        if( c1>c0*0.995 ) r = 0;
        else if( (i=in_parts())>0 ) {                        // and elsewhere?  They may be all over it: then to say which takes much
          double d[2]; Params T = real; uint j,k;
          for( k=0; k<2; k++ ) { T.own = k ? p : 0; CO.count(); for( j=0; j<PARTS; j++ ) code_coefs( SA, *B, T, part( j, PARTS, i ), i ); d[k] = double(CO.cost)/65536/8; }
          CO.count(); code_own( p, w, B->mcuy ); s = double(CO.cost)/65536/8;
          if( opt_v>1 ) printf( "  elsewhere: %.1f, was %.1f, and %.1f to say which\n", d[1], d[0], s );
          if( s+(d[1]-d[0])*B->mcuy/(i*PARTS)>c0-c1 ) r = 0;
        }
      }
    }
    free(c); free(p);
    return r;
  }
  // Then what each really takes, some times, as that depends on which others there are
  void choose( void ) {
    const uint n = B->mcux*B->mcuy; uint i,j,blocks=0,left=6; Costs E; Params Q = real; double c,best_c,rest=0; byte *o,*p;
    if( real.M.mode==PIX_NONE ) return;
    for( i=0; i<B->nc; i++ ) blocks += B->c[i].h*B->c[i].v*n;
    o = (byte*)malloc( n ); p = (byte*)malloc( n ); if( !o || !p ) out_of_memory();
    float *g = (float*)malloc( n*sizeof(float) ), from=4; if( g==0 ) out_of_memory();
    misfits( real.M, g ); j = 24000/(blocks/B->mcuy)+1;
    const uint large = j<B->mcuy; if( large ) from = misfits_from( g, j );
    for( i=j=0; j<n; j++ ) { o[j] = (g[j]>=from) && (from>0); i += o[j]; }
    free(g);
    if( i || (blocks<=12000) ) {                             // (all of a small image is looked at anyway)
      best_c = all_of( real );
      for( Q.own=o; left--; ) {
        E.init( n ); c = all_of( Q, &E );
        if( opt_v>1 ) { for( i=j=0; j<n; j++ ) i += o[j]; printf( "  %u of %u MCUs not from file1: %.1f, was %.1f\n", i, n, c, best_c ); }
        const uint better = c<best_c-(real.own ? 0 : 2), enough = c>best_c*0.999;
        if( better ) {
          for( rest=0,i=j=0; j<n; j++ ) if( o[j]==0 ) { rest += E.a[j]; i++; }
          rest = i ? rest/i*n/blocks : 0;                    // bits for a block that is from A
          best_c = c; real = Q; if( own==0 ) { own = (byte*)malloc( n ); if( own==0 ) out_of_memory(); } memcpy( own, o, n ); real.own = own; }
        memcpy( p, o, n );
        for( j=0; j<n; j++ ) o[j] = (E.b[j]>0) && (E.b[j]+3<E.a[j]);
        E.done();
        if( memcmp( p, o, n ) && ((better && !enough) || ((left==5) && !large)) ) continue;            // (the first is only a guess, but for large images)
        // Is another model better for the rest now?
        if( (real.own==0) || (left==0) || (rest<1) ) break;
        const uint was = real.f_fit; Q = real;
        for( i=0; i<(f_new ? 3u : 2u); i++ ) if( i!=was ) {
          Q.f_fit = i; c = all_of( Q ); if( opt_v>1 ) printf( "  that with model %u: %.1f\n", i, c );
          if( c<best_c ) { best_c = c; real.f_fit = i; }
        }
        if( real.f_fit==was ) break;
        Q = real; Q.own = o; left = left<2 ? left : 2;
      }
    }
    free(o); free(p);
  }
  // What P points to is there until this
  void forget( void ) { uint i; real_map.done(); real_warp.done(); free( own ); own = 0; for( i=0; i<tints.n; i++ ) { tints.p[i]->done(); free( tints.p[i] ); } tints.done(); }
};
