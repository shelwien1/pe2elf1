// Loops that jpegdiff spends its time in, plain and with AVX2 (see jpgcore.inc).
//
// Both do the same operations in the same order, for floats too: sums are made in 8
// lanes, that are added in the end.  (But for that the compiler may use FMA, and a*b+c
// is not rounded in between then.  This matters for the search only, where another
// last bit may choose another one of two ways that are as good.)
//
// n is a multiple of 8, unless it says otherwise.

static uint up8( uint n ) { return (n+7)&~7u; }

#if F_AVX2

// (Memory is to be read as what it is there as, or by ld(); compilers count on it.)
typedef __m256i I8;                     // 8 ints
typedef int V8 __attribute__((vector_size(32)));                 // the same, with operators
typedef __m256  F8;                     // 8 floats
typedef __m256d D4;                     // 4 doubles

static inline I8 ld( const void* p ) { return _mm256_loadu_si256( (const __m256i*)p ); }
static inline void st( void* p, I8 x ) { _mm256_storeu_si256( (__m256i*)p, x ); }
// 8 ints to bytes, those out of range to the nearest one
static inline void store_bytes( byte* p, I8 x ) {
  const __m128i a = _mm_packs_epi32( _mm256_castsi256_si128( x ), _mm256_extracti128_si256( x, 1 ) );
  _mm_storel_epi64( (__m128i*)p, _mm_packus_epi16( a, a ) );
}
static inline I8 ld_bytes( const byte* p ) { return _mm256_cvtepu8_epi32( _mm_loadl_epi64( (const __m128i*)p ) ); }
static inline F8 ld_float( const byte* p ) { return _mm256_cvtepi32_ps( ld_bytes( p ) ); }
static inline F8 ld_float( const float* p ) { return _mm256_loadu_ps( p ); }
#ifdef NO_FMA                           // to compare the two versions: compile with -ffp-contract=off, too
static inline F8 madd( F8 a, F8 b, F8 c ) { return _mm256_add_ps( _mm256_mul_ps( a, b ), c ); }
static inline D4 madd( D4 a, D4 b, D4 c ) { return _mm256_add_pd( _mm256_mul_pd( a, b ), c ); }
#else
static inline F8 madd( F8 a, F8 b, F8 c ) { return _mm256_fmadd_ps( a, b, c ); }
static inline D4 madd( D4 a, D4 b, D4 c ) { return _mm256_fmadd_pd( a, b, c ); }
#endif

static inline float sum8( F8 z ) {
  __m128 a = _mm_add_ps( _mm256_castps256_ps128( z ), _mm256_extractf128_ps( z, 1 ) );
  a = _mm_add_ps( a, _mm_movehl_ps( a, a ) );
  return _mm_cvtss_f32( _mm_add_ss( a, _mm_shuffle_ps( a, a, 1 ) ) );
}
static inline sqword sum_64( I8 z ) {
  __m128i a = _mm_add_epi64( _mm256_castsi256_si128( z ), _mm256_extracti128_si256( z, 1 ) );
  return _mm_cvtsi128_si64( _mm_add_epi64( a, _mm_unpackhi_epi64( a, a ) ) );
}
// x>>n for 64 bits
template<uint n> static inline I8 sar64( I8 x ) {
  const I8 m = _mm256_set1_epi64x( sqword(1)<<(63-n) );
  return _mm256_sub_epi64( _mm256_xor_si256( _mm256_srli_epi64( x, n ), m ), m );
}
// x/(1<<n) for 64 bits, n<=32, as C has it: towards 0
template<uint n> static inline I8 div64( I8 x ) {
  return sar64<n>( _mm256_add_epi64( x, _mm256_srli_epi64( _mm256_srai_epi32( x, 31 ), 64-n ) ) );
}
// The low halves of 4+4
static inline I8 pack64( I8 a, I8 b ) {
  return _mm256_permute4x64_epi64( _mm256_castps_si256( _mm256_shuffle_ps( _mm256_castsi256_ps( a ), _mm256_castsi256_ps( b ), 0x88 ) ), 0xD8 );
}
static inline void transpose8( I8* r ) {
  I8 a[8],b[8]; uint i;
  for( i=0; i<8; i+=2 ) { a[i] = _mm256_unpacklo_epi32( r[i], r[i+1] ); a[i+1] = _mm256_unpackhi_epi32( r[i], r[i+1] ); }
  for( i=0; i<8; i+=4 ) {
    b[i]   = _mm256_unpacklo_epi64( a[i], a[i+2] );   b[i+1] = _mm256_unpackhi_epi64( a[i], a[i+2] );
    b[i+2] = _mm256_unpacklo_epi64( a[i+1], a[i+3] ); b[i+3] = _mm256_unpackhi_epi64( a[i+1], a[i+3] );
  }
  for( i=0; i<4; i++ ) { r[i] = _mm256_permute2x128_si256( b[i], b[i+4], 0x20 ); r[i+4] = _mm256_permute2x128_si256( b[i], b[i+4], 0x31 ); }
}

// o = the sum of T[q*stride+..]*w[q], for m of them
template<class T> static void combine( float* o, const T* t, size_t stride, const float* w, uint m, uint n ) {
  uint l,q;
  for( l=0; l+32<=n; l+=32 ) {
    F8 a,b,c,d; a = b = c = d = _mm256_setzero_ps(); const T* s = t+l;
    for( q=0; q<m; q++,s+=stride ) {
      const F8 v = _mm256_broadcast_ss( w+q );
      a = madd( v, ld_float( s ), a ); b = madd( v, ld_float( s+8 ), b ); c = madd( v, ld_float( s+16 ), c ); d = madd( v, ld_float( s+24 ), d );
    }
    _mm256_storeu_ps( o+l, a ); _mm256_storeu_ps( o+l+8, b ); _mm256_storeu_ps( o+l+16, c ); _mm256_storeu_ps( o+l+24, d );
  }
  for( ; l<n; l+=8 ) {
    F8 a = _mm256_setzero_ps(); const T* s = t+l;
    for( q=0; q<m; q++,s+=stride ) a = madd( _mm256_broadcast_ss( w+q ), ld_float( s ), a );
    _mm256_storeu_ps( o+l, a );
  }
}
// The same of any lines t[q], then times z
static void combine( float* o, const float* const* t, size_t at, const float* w, uint m, const float* z, uint n ) {
  uint l,q;
  for( l=0; l+32<=n; l+=32 ) {
    F8 a,b,c,d; a = b = c = d = _mm256_setzero_ps();
    for( q=0; q<m; q++ ) {
      const F8 v = _mm256_broadcast_ss( w+q ); const float* s = t[q]+at+l;
      a = madd( v, ld_float( s ), a ); b = madd( v, ld_float( s+8 ), b ); c = madd( v, ld_float( s+16 ), c ); d = madd( v, ld_float( s+24 ), d );
    }
    _mm256_storeu_ps( o+l, _mm256_mul_ps( a, ld_float( z+l ) ) );       _mm256_storeu_ps( o+l+8, _mm256_mul_ps( b, ld_float( z+l+8 ) ) );
    _mm256_storeu_ps( o+l+16, _mm256_mul_ps( c, ld_float( z+l+16 ) ) ); _mm256_storeu_ps( o+l+24, _mm256_mul_ps( d, ld_float( z+l+24 ) ) );
  }
  for( ; l<n; l+=8 ) {
    F8 a = _mm256_setzero_ps();
    for( q=0; q<m; q++ ) a = madd( _mm256_broadcast_ss( w+q ), ld_float( t[q]+at+l ), a );
    _mm256_storeu_ps( o+l, _mm256_mul_ps( a, ld_float( z+l ) ) );
  }
}
static float dot( const float* w, const byte* s, uint n ) {
  uint i; F8 z = _mm256_setzero_ps();
  for( i=0; i<n; i+=8 ) z = madd( _mm256_loadu_ps( w+i ), ld_float( s+i ), z );
  return sum8( z );
}
static void scale_to( float* o, const float* s, const float* z, uint n ) { uint l; for( l=0; l<n; l+=8 ) _mm256_storeu_ps( o+l, _mm256_mul_ps( _mm256_loadu_ps( s+l ), _mm256_loadu_ps( z+l ) ) ); }
static void roots( float* o, const float* s, uint n ) { uint l; for( l=0; l<n; l+=8 ) _mm256_storeu_ps( o+l, _mm256_sqrt_ps( _mm256_loadu_ps( s+l ) ) ); }

// o[x*to+j] = s[j*from+x], for x<n and j<8; any n
static void to_columns( float* o, size_t to, const float* s, size_t from, uint n ) {
  uint x,j;
  for( x=0; x+8<=n; x+=8,s+=8 ) {
    I8 v[8]; for( j=0; j<8; j++ ) v[j] = ld( s+j*from );
    transpose8( v );
    for( j=0; j<8; j++,o+=to ) st( o, v[j] );
  }
  for( ; x<n; x++,s++,o+=to ) for( j=0; j<8; j++ ) o[j] = s[j*from];
}

// The products of rows j<=k of F, but for that of the last with itself, are added to
// the lanes Z.
template<uint K> static inline void gram_row( const float* u, const float* v, size_t stride, float* Z, uint n ) {
  F8 a,b,c,d; uint l;
  a = _mm256_loadu_ps( Z ); if( K>1 ) b = _mm256_loadu_ps( Z+8 ); if( K>2 ) c = _mm256_loadu_ps( Z+16 ); if( K>3 ) d = _mm256_loadu_ps( Z+24 );
  for( l=0; l<n; l+=8 ) {
    const F8 x = _mm256_loadu_ps( u+l );
    a = madd( x, _mm256_loadu_ps( v+l ), a );
    if( K>1 ) b = madd( x, _mm256_loadu_ps( v+stride+l ), b );
    if( K>2 ) c = madd( x, _mm256_loadu_ps( v+stride*2+l ), c );
    if( K>3 ) d = madd( x, _mm256_loadu_ps( v+stride*3+l ), d );
  }
  _mm256_storeu_ps( Z, a ); if( K>1 ) _mm256_storeu_ps( Z+8, b ); if( K>2 ) _mm256_storeu_ps( Z+16, c ); if( K>3 ) _mm256_storeu_ps( Z+24, d );
}
static void gram( const float* F, size_t stride, uint rows, float* Z, uint n ) {
  uint j,k;
  for( j=0; j+1<rows; j++ ) {
    const float* u = F+j*stride;
    for( k=j; k+4<=rows; k+=4,Z+=32 ) gram_row<4>( u, F+k*stride, stride, Z, n );
    switch( rows-k ) {
    case 3: gram_row<3>( u, F+k*stride, stride, Z, n ); break;
    case 2: gram_row<2>( u, F+k*stride, stride, Z, n ); break;
    case 1: gram_row<1>( u, F+k*stride, stride, Z, n ); break;
    }
    Z += (rows-k)*8;
  }
}
static void add_lanes( double* G, const float* Z, uint n ) { uint l; for( l=0; l<n; l+=4 ) _mm256_storeu_pd( G+l, _mm256_add_pd( _mm256_loadu_pd( G+l ), _mm256_cvtps_pd( _mm_loadu_ps( Z+l ) ) ) ); }

// The sum of (u-y)^2*v, for m lines u; any m
static void distances( float* o, const float* u, size_t stride, uint m, const float* y, const float* v, uint n ) {
  uint c,l;
  for( c=0; c+4<=m; c+=4 ) {
    const float* s = u+c*stride; F8 z0,z1,z2,z3,d; z0 = z1 = z2 = z3 = _mm256_setzero_ps();
    for( l=0; l<n; l+=8 ) {
      const F8 a = _mm256_loadu_ps( y+l ), b = _mm256_loadu_ps( v+l );
      d = _mm256_sub_ps( _mm256_loadu_ps( s+l ), a );          z0 = madd( _mm256_mul_ps( d, d ), b, z0 );
      d = _mm256_sub_ps( _mm256_loadu_ps( s+stride+l ), a );   z1 = madd( _mm256_mul_ps( d, d ), b, z1 );
      d = _mm256_sub_ps( _mm256_loadu_ps( s+stride*2+l ), a ); z2 = madd( _mm256_mul_ps( d, d ), b, z2 );
      d = _mm256_sub_ps( _mm256_loadu_ps( s+stride*3+l ), a ); z3 = madd( _mm256_mul_ps( d, d ), b, z3 );
    }
    o[c] = sum8( z0 ); o[c+1] = sum8( z1 ); o[c+2] = sum8( z2 ); o[c+3] = sum8( z3 );
  }
  for( ; c<m; c++ ) {
    const float* s = u+c*stride; F8 z = _mm256_setzero_ps();
    for( l=0; l<n; l+=8 ) { const F8 d = _mm256_sub_ps( _mm256_loadu_ps( s+l ), _mm256_loadu_ps( y+l ) ); z = madd( _mm256_mul_ps( d, d ), _mm256_loadu_ps( v+l ), z ); }
    o[c] = sum8( z );
  }
}

// For each c<C the least of d[l]+h[c+C-1-l], and the first l that has it.  Arrays have
// 4 more than that.
static void least_step( double* o, int* at, const double* d, const double* h, uint C ) {
  uint c,l;
  for( c=0; c<C; c+=4 ) {
    D4 best = _mm256_set1_pd( 1e30 ), bi = _mm256_setzero_pd(), i = _mm256_setzero_pd(); const D4 one = _mm256_set1_pd( 1 );
    const double* p = h+c+C-1;
    for( l=0; l<C; l++,p--,i=_mm256_add_pd( i, one ) ) {
      const D4 e = _mm256_add_pd( _mm256_broadcast_sd( d+l ), _mm256_loadu_pd( p ) ), m = _mm256_cmp_pd( e, best, _CMP_LT_OQ );
      best = _mm256_blendv_pd( best, e, m ); bi = _mm256_blendv_pd( bi, i, m );
    }
    _mm256_storeu_pd( o+c, best ); _mm_storeu_si128( (__m128i*)(at+c), _mm256_cvttpd_epi32( bi ) );
  }
}

// Turns n vectors (cr,ci) by (dr,di) each, after adding them up; n a multiple of 4.
static double turn_all( double* cr, double* ci, const double* dr, const double* di, uint n ) {
  uint q; D4 re = _mm256_setzero_pd(), im = re; double a[4],b[4];
  for( q=0; q<n; q+=4 ) {
    const D4 x = _mm256_loadu_pd( cr+q ), y = _mm256_loadu_pd( ci+q ), c = _mm256_loadu_pd( dr+q ), s = _mm256_loadu_pd( di+q );
    re = _mm256_add_pd( re, x ); im = _mm256_add_pd( im, y );
    _mm256_storeu_pd( cr+q, _mm256_sub_pd( _mm256_mul_pd( x, c ), _mm256_mul_pd( y, s ) ) );
    _mm256_storeu_pd( ci+q, madd( x, s, _mm256_mul_pd( y, c ) ) );
  }
  _mm256_storeu_pd( a, re ); _mm256_storeu_pd( b, im );
  const double r = (a[0]+a[1])+(a[2]+a[3]), i = (b[0]+b[1])+(b[2]+b[3]);
  return r*r+i*i;
}

#else

template<class T> static void combine( float* o, const T* t, size_t stride, const float* w, uint m, uint n ) {
  uint l,q; memset( o, 0, n*sizeof(float) );
  for( q=0; q<m; q++,t+=stride ) { const float v = w[q]; for( l=0; l<n; l++ ) o[l] += v*t[l]; }
}
static void combine( float* o, const float* const* t, size_t at, const float* w, uint m, const float* z, uint n ) {
  uint l,q; memset( o, 0, n*sizeof(float) );
  for( q=0; q<m; q++ ) { const float* s = t[q]+at; const float v = w[q]; for( l=0; l<n; l++ ) o[l] += v*s[l]; }
  for( l=0; l<n; l++ ) o[l] *= z[l];
}
static void to_columns( float* o, size_t to, const float* s, size_t from, uint n ) {
  uint x,j; for( x=0; x<n; x++,s++,o+=to ) for( j=0; j<8; j++ ) o[j] = s[j*from];
}
static float sum8( const float* z ) { return ((z[0]+z[4])+(z[2]+z[6]))+((z[1]+z[5])+(z[3]+z[7])); }
static float dot( const float* w, const byte* s, uint n ) {
  uint i,m; float z[8] = {0,0,0,0,0,0,0,0};
  for( i=0; i<n; i+=8 ) for( m=0; m<8; m++ ) z[m] += w[i+m]*s[i+m];
  return sum8( z );
}
static void scale_to( float* o, const float* s, const float* z, uint n ) { uint l; for( l=0; l<n; l++ ) o[l] = s[l]*z[l]; }
static void roots( float* o, const float* s, uint n ) { uint l; for( l=0; l<n; l++ ) o[l] = sqrtf( s[l] ); }
static void gram( const float* F, size_t stride, uint rows, float* Z, uint n ) {
  uint j,k,l,m;
  for( j=0; j+1<rows; j++ ) for( k=j; k<rows; k++,Z+=8 ) {
    const float *u = F+j*stride, *v = F+k*stride; float z[8]; memcpy( z, Z, sizeof(z) );
    for( l=0; l<n; l+=8 ) for( m=0; m<8; m++ ) z[m] += u[l+m]*v[l+m];
    memcpy( Z, z, sizeof(z) );
  }
}
static void add_lanes( double* G, const float* Z, uint n ) { uint l; for( l=0; l<n; l++ ) G[l] += Z[l]; }
static void distances( float* o, const float* u, size_t stride, uint m, const float* y, const float* v, uint n ) {
  uint c,l,k;
  for( c=0; c<m; c++,u+=stride ) {
    float z[8] = {0,0,0,0,0,0,0,0};
    for( l=0; l<n; l+=8 ) for( k=0; k<8; k++ ) { const float d = u[l+k]-y[l+k]; z[k] += d*d*v[l+k]; }
    o[c] = sum8( z );
  }
}
static void least_step( double* o, int* at, const double* d, const double* h, uint C ) {
  uint c,l;
  for( c=0; c<C; c++ ) {
    double best = 1e30; int bi = 0;
    for( l=0; l<C; l++ ) { const double e = d[l]+h[c+C-1-l]; if( e<best ) { best = e; bi = int(l); } }
    o[c] = best; at[c] = bi;
  }
}
static double turn_all( double* cr, double* ci, const double* dr, const double* di, uint n ) {
  uint q,m; double a[4] = {0,0,0,0}, b[4] = {0,0,0,0};
  for( q=0; q<n; q+=4 ) for( m=0; m<4; m++ ) {
    const double x = cr[q+m], y = ci[q+m], c = dr[q+m], s = di[q+m];
    a[m] += x; b[m] += y; cr[q+m] = x*c-y*s; ci[q+m] = x*s+y*c;
  }
  const double r = (a[0]+a[1])+(a[2]+a[3]), i = (b[0]+b[1])+(b[2]+b[3]);
  return r*r+i*i;
}

#endif
