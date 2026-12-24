// The points of a fingerprint: places in the image that stand out, and a pair of
// hashes for each of what it looks like around it.  A part of the image has the
// ones that are in it, wherever it was cut and whatever was put around it.
//
//  1. The image, scaled to about 160x120, is blurred more and more.  Between two
//     such steps a light or dark spot changes most at the scale that is its size,
//     so the points are where the difference is the largest or smallest among all
//     its neighbours, in both directions and in scale.  Edges are no use, as they
//     look the same all along.  Of the rest the strongest are kept.
//  2. A square around it, whose side is 11 times the size, is made into hashes
//     as the parts of the image are (see jpgfp.cpp), but of its lowest 35
//     frequencies.  The second hash looks at the same ones as the first with u
//     and v swapped.  So it is known for these too what they would be if the
//     image were rotated or mirrored.
//
// Like the rest it is all in integers.

struct Points {
  enum {
    AREA  = 160*120,      // pixels of the scaled image
    GRID  = 16,
    FREQ  = 7,            // frequencies u+v up to this
    COEF  = 35,           // which are this many
    STEPS = 3,            // scales in an octave
    FINE  = 16,           // parts of such a step
    LEAST = 32,           // the least difference that counts, half a grey level
    EDGE  = 12,           // how much longer than wide a spot can be, about
    OCTS  = 8,
  };

  int  cos_p[FREQ+1][GRID];
  int  wt[COEF];
  byte fu[COEF], fv[COEF];                 // which frequency coefficient i is
  byte pick[2*FP_DIG][FP_PICK], odd[2*FP_DIG][FP_PICK];     // as Hasher's
  enum { RMAX = 12 };
  int  gk[STEPS+3][RMAX+1], gr[STEPS+3];   // blurs from one step to the next
  int  size[(STEPS+2)*FINE];               // of a spot in pixels, *64

  static void* get( size_t n ) {
    void* p = malloc( n );
    if( p==0 ) { fprintf( stderr, "jpgfp: out of memory\n" ); exit(2); }
    return p;
  }

  struct Img {
    int* p; int w,h;
    void alloc( int _w, int _h ) { w=_w; h=_h; p=(int*)get( size_t(w)*h*sizeof(int) ); }
    int* row( int y ) const { return p+size_t(y)*w; }
  };

  static double sigma( double k ) { return 1.6*pow( 2.0, k/STEPS ); }

  void kernel( uint i, double var ) {
    double t = 0; int j,r = int(ceil( sqrt(var)*3 )), s = 0;
    for( j=0; j<=r; j++ ) t += (j?2:1)*exp( -j*j/(2*var) );
    for( j=1; j<=r; j++ ) s += 2*( gk[i][j] = Hasher::rnd( 16384*exp( -j*j/(2*var) )/t ) );
    gk[i][0] = 16384-s; gr[i] = r;
  }

  void init( void ) {
    const double pi = 3.14159265358979323846;
    byte  pool[COEF], turned[COEF];
    uint  u,v,x,i,j,k,left;
    qword s;
    kernel( 0, sigma(0)*sigma(0)-0.25 );
    for( i=1; i<STEPS+3; i++ ) kernel( i, sigma(i)*sigma(i)-sigma(i-1)*sigma(i-1) );
    for( i=0; i<(STEPS+2)*FINE; i++ ) size[i] = Hasher::rnd( 64*sigma( double(i)/FINE ) );
    for( u=0; u<=FREQ; u++ ) for( x=0; x<GRID; x++ ) cos_p[u][x] = Hasher::rnd( 16384*cos( pi*(2*x+1)*u/(2*GRID) ) );
    for( i=0,u=0; u<=FREQ; u++ ) for( v=0; u+v<=FREQ; v++ ) if( u+v ) {
      fu[i] = byte(u); fv[i] = byte(v);
      wt[i++] = Hasher::rnd( 256*pow( double(u*u+v*v), 0.6 )*((u&&v) ? sqrt(2.0) : 1) );
    }
    for( i=0; i<COEF; i++ ) for( j=0; j<COEF; j++ ) if( (fu[i]==fv[j]) && (fv[i]==fu[j]) ) turned[i] = byte(j);
    for( i=0,left=0,s=1000; i<FP_DIG; i++ ) for( j=0; j<FP_PICK; ) {
      if( left==0 ) for( ; left<COEF; left++ ) pool[left] = byte(left);
      k = uint( pjpg::cf_mix( s++ ) % left );
      for( x=0; x<j; x++ ) if( pick[i][x]==pool[k] ) break;
      if( x<j ) { if( left<=j ) left = 0; continue; }     // has it already
      pick[i][j] = pool[k]; pick[FP_DIG+i][j++] = turned[pool[k]];
      pool[k] = pool[--left];
    }
    for( i=0; i<2*FP_DIG; i++ ) for( j=0; j<FP_PICK; j++ ) odd[i][j] = byte( (fu[pick[i][j]]&1) + (fv[pick[i][j]]&1)*2 );
  }

  // See Hasher::signs().
  uint signs( uint n, uint h ) const {
    uint q,r = 0;
    for( q=0; q<FP_DIG; q++ ) r = r*8 + odd[n*FP_DIG+q][ (h>>((FP_DIG-1-q)*3+1))&3 ];
    return r;
  }

  void blur( const Img& a, const Img& b, uint i ) const {
    const int *g=gk[i], r=gr[i], w=a.w, h=a.h; int x,y,j;
    int* t = (int*)get( (size_t(w)*h+w+2*RMAX)*sizeof(int) );  int* l = t+size_t(w)*h+RMAX;
    for( y=0; y<h; y++ ) {
      int* o = t+size_t(y)*w;
      memcpy( l, a.row(y), w*sizeof(int) );
      for( j=1; j<=r; j++ ) { l[-j] = l[0]; l[w-1+j] = l[w-1]; }
      for( x=0; x<w; x++ ) o[x] = l[x]*g[0]+8192;
      for( j=1; j<=r; j++ ) for( x=0; x<w; x++ ) o[x] += (l[x-j]+l[x+j])*g[j];
      for( x=0; x<w; x++ ) o[x] >>= 14;
    }
    for( y=0; y<h; y++ ) {
      const int* c = t+size_t(y)*w; int* o = b.row(y);
      for( x=0; x<w; x++ ) o[x] = c[x]*g[0]+8192;
      for( j=1; j<=r; j++ ) {
        const int *p = t+size_t(y-j<0 ? 0 : y-j)*w, *q = t+size_t(y+j>=h ? h-1 : y+j)*w;
        for( x=0; x<w; x++ ) o[x] += (p[x]+q[x])*g[j];
      }
      for( x=0; x<w; x++ ) o[x] >>= 14;
    }
    free( t );
  }

  // Box b of plane L, scaled to o's size, times mul/256, added to o.
  static void scaled( const Plane& L, const Box& b, int mul, const Img& o ) {
    const uint w=uint(o.w), h=uint(o.h); uint x,y,k,l; sqword s;
    Vec<Hasher::Part> X,Y; X.init(); Y.init();
    uint* ox = (uint*)get( (w+1)*sizeof(uint) ); uint* oy = (uint*)get( (h+1)*sizeof(uint) );
    sqword* t = (sqword*)get( w*sizeof(sqword) );
    const sqword lx = Hasher::parts( X, ox, b.x0, b.x1, L.ux, L.w, w ), ly = Hasher::parts( Y, oy, b.y0, b.y1, L.uy, L.h, h );
    for( y=0; y<h; y++ ) {
      memset( t, 0, w*sizeof(sqword) );
      for( l=oy[y]; l<oy[y+1]; l++ ) {
        const int* p = L.p + size_t(Y.p[l].at)*L.w;
        for( x=0; x<w; x++ ) {
          for( s=0,k=ox[x]; k<ox[x+1]; k++ ) s += p[X.p[k].at]*X.p[k].wt;
          t[x] += s/lx*Y.p[l].wt;
        }
      }
      for( x=0; x<w; x++ ) o.row(int(y))[x] += int( t[x]/ly*mul/256 );
    }
    X.done(); Y.done(); free(ox); free(oy); free(t);
  }

  struct Spot { int v, o, x, y, s; };      // how strong; x,y in pixels of octave o *64; the size's index

  static int by_strength( const void* a, const void* b ) {
    const Spot *p=(const Spot*)a, *q=(const Spot*)b;
    if( p->v!=q->v ) return p->v>q->v ? -1 : 1;
    if( p->o!=q->o ) return p->o<q->o ? -1 : 1;
    if( p->y!=q->y ) return p->y<q->y ? -1 : 1;
    if( p->x!=q->x ) return p->x<q->x ? -1 : 1;
    return p->s<q->s ? -1 : p->s>q->s;
  }

  // Of the parabola through the values before, at and after an extreme, where the
  // top is, in 1/64.
  static int top( int a, int v, int b ) {
    const int d = a+b-2*v; if( d==0 ) return 0;
    const int t = 32*(a-b)/d; return t<-32 ? -32 : t>32 ? 32 : t;
  }

  // The spots in octave o, whose blurred images are G.
  static void spots( const Img* G, int o, Vec<Spot>& V ) {
    const int w=G[0].w, h=G[0].h; int k,l,x,y,i,j; Img D[STEPS+2]; Spot c;
    for( k=0; k<STEPS+2; k++ ) { D[k].alloc( w, h ); for( i=0; i<w*h; i++ ) D[k].p[i] = G[k+1].p[i]-G[k].p[i]; }
    for( k=1; k<=STEPS; k++ ) for( y=3; y<h-3; y++ ) for( x=3; x<w-3; x++ ) {
      const int *p=D[k].row(y)+x, v=*p; uint ok = (v>=LEAST) || (v<=-LEAST);
      for( l=-1; (l<=1) && ok; l++ ) { const int* q = D[k+l].row(y)+x;
        for( j=-1; (j<=1) && ok; j++ ) for( i=-1; i<=1; i++ ) if( (l || j || i) && (v>0 ? q[j*w+i]>=v : q[j*w+i]<=v) ) { ok = 0; break; }
      }
      if( ok==0 ) continue;
      const sqword xx=p[1]+p[-1]-2*v, yy=p[w]+p[-w]-2*v, xy=p[w+1]+p[-w-1]-p[w-1]-p[1-w], det=16*xx*yy-xy*xy;
      if( (det<=0) || (16*(xx+yy)*(xx+yy)>=det*EDGE) ) continue;
      c.v = v<0 ? -v : v; c.o = o;
      c.x = x*64 + top( p[-1], v, p[1] ); c.y = y*64 + top( p[-w], v, p[w] );
      c.s = k*FINE + top( D[k-1].row(y)[x], v, D[k+1].row(y)[x] )*FINE/64;
      V.add( c );
    }
    for( k=0; k<STEPS+2; k++ ) free( D[k].p );
  }

  // The hashes of what is around c in image I.
  void describe( const Img& I, const Spot& c, uint* h ) const {
    sqword t[FREQ+1][GRID], f[COEF], m, s; int g[GRID][GRID], x,y,i,j; uint k,n,q;
    const int d = size[c.s]*7/10, mx=(I.w-1)*64, my=(I.h-1)*64;
    for( j=0; j<GRID; j++ ) for( i=0; i<GRID; i++ ) {
      x = c.x+(2*i-GRID+1)*d/2; x = x<0 ? 0 : x>mx ? mx : x;
      y = c.y+(2*j-GRID+1)*d/2; y = y<0 ? 0 : y>my ? my : y;
      const int *a=I.row(y>>6)+(x>>6), *b = y<my ? a+I.w : a, r = x<mx, u=x&63, v=y&63;
      g[j][i] = ((a[0]*(64-u)+a[r]*u)>>3)*(64-v) + ((b[0]*(64-u)+b[r]*u)>>3)*v;
    }
    for( k=0; k<=FREQ; k++ ) for( i=0; i<GRID; i++ ) for( t[k][i]=0,j=0; j<GRID; j++ ) t[k][i] += sqword(g[j][i])*cos_p[k][j];
    for( n=0; n<COEF; n++ ) {
      for( f[n]=0,i=0; i<GRID; i++ ) f[n] += (t[fv[n]][i]>>12)*cos_p[fu[n]][i];
      f[n] = (f[n]>>16)*wt[n];
    }
    for( n=0; n<2; n++ ) for( h[n]=0,q=0; q<FP_DIG; q++ ) {
      const byte* a = pick[n*FP_DIG+q];
      for( k=0,m=-1,i=0; i<FP_PICK; i++ ) { s = f[a[i]]; if( s<0 ) s = -s; if( s>m ) { m = s; k = uint(i); } }
      h[n] = h[n]*8 + k*2 + (f[a[k]]<0);
    }
  }

  static int root( qword v ) { qword r = qword( sqrt( double(v) ) ); while( r*r>v ) r--; while( (r+1)*(r+1)<=v ) r++; return int(r); }

  // The points of box b of the image, which is planes A and B as from
  // Hasher::planes().
  void find( const Plane& A, const Plane& B, const Box& b, FPP& F ) const {
    const sqword bw=b.x1-b.x0, bh=b.y1-b.y0, lng = A.tx>A.ty ? A.tx : A.ty;
    int o,no,w,h,x,y; uint i,k,n; size_t e;
    Img G[OCTS][STEPS+3], I; Vec<Spot> V; int at[FP_POINTS][3];
    F.np = 0;
    if( (bw<A.ux*24) || (bh<A.uy*24) ) return;
    w = root( qword(AREA)*qword(bw)/qword(bh) ); h = root( qword(AREA)*qword(bh)/qword(bw) );
    if( (w>bw/A.ux) || (h>bh/A.uy) ) { w = int(bw/A.ux); h = int(bh/A.uy); }     // that is all there is
    if( (w<24) || (h<24) ) return;
    const int w0 = w, h0 = h;
    I.alloc( w, h ); memset( I.p, 0, size_t(w)*h*sizeof(int) );
    scaled( A, b, 256, I ); if( B.p ) scaled( B, b, 69, I );
    V.init();
    for( no=0; (no<OCTS) && (I.w>=20) && (I.h>=20); no++ ) {
      for( k=0; k<STEPS+3; k++ ) {
        G[no][k].alloc( I.w, I.h );
        if( k ) blur( G[no][k-1], G[no][k], k );
        else if( no==0 ) blur( I, G[no][0], 0 );
        else memcpy( G[no][0].p, I.p, size_t(I.w)*I.h*sizeof(int) );
      }
      spots( G[no], no, V );
      free( I.p );
      const Img& T = G[no][STEPS]; I.alloc( T.w/2, T.h/2 );
      for( y=0; y<I.h; y++ ) for( x=0; x<I.w; x++ ) { const int *p=T.row(y*2)+x*2, *q=p+T.w; I.row(y)[x] = (p[0]+p[1]+q[0]+q[1]+2)>>2; }
    }
    free( I.p );
    // The strongest, but not two of the same spot.
    if( V.n ) qsort( V.p, V.n, sizeof(Spot), by_strength );
    const int big = Hasher::rnd( 16*log2( 1.6*double(bw)/w0/double(lng) ) );
    for( n=0,e=0; (e<V.n) && (n<FP_POINTS); e++ ) {
      const Spot& c = V.p[e]; const int px=(c.x+32)<<c.o, py=(c.y+32)<<c.o, ps=size[c.s]<<c.o;
      for( i=0; i<n; i++ ) {
        const sqword dx=px-at[i][0], dy=py-at[i][1], z = ps<at[i][2] ? ps : at[i][2];
        if( dx*dx+dy*dy<z*z ) break;
      }
      if( i<n ) continue;
      at[n][0] = px; at[n][1] = py; at[n][2] = ps;
      Point& t = F.pt[n++];
      t.x = word( (b.x0*64*w0+px*bw)/(64*w0)*FP_PLACE/lng ); t.y = word( (b.y0*64*h0+py*bh)/(64*h0)*FP_PLACE/lng );
      x = big+FP_SIZE0+c.o*16+c.s*16/(STEPS*FINE); t.s = byte( x<0 ? 0 : x>255 ? 255 : x );
      describe( G[c.o][(c.s+FINE/2)/FINE], c, t.h );
    }
    F.np = n;
    for( o=0; o<no; o++ ) for( k=0; k<STEPS+3; k++ ) free( G[o][k].p );
    V.done();
  }
};
