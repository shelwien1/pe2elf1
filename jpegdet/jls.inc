//=============================================================================
// JPEG-LS scans (ITU-T T.87), lossless or near-lossless, restart intervals
// included.  The decoder half of pjpg's codec, which follows CharLS.
//
// Unlike every other scan type here, this one has to be decoded for real: the
// context of a sample, and with it how many bits its code takes, comes from the
// reconstructed samples around it.  Two lines per component are all that is
// kept.
//
// The gradients Rd-Rb, Rb-Rc, Rc-Ra around a sample, quantised by T1..T3, make
// one of 365 contexts with its sign folded.  The median of Ra, Rb, Ra+Rb-Rc
// corrected by the context's bias C predicts the sample, and the error, modulo
// the range, is Golomb-coded with a k from the context's A and N, the length of
// a code being limited.  Where the gradients are all 0, a run of Ra is coded
// instead, and the sample that ends it has two contexts of its own.
//
// MAXVAL below 2^P-1, which an LSE can ask for: T.87 takes RANGE, LIMIT and the
// clamp from it, CharLS does not (with RESET 64 it only sets the thresholds'
// defaults, otherwise it is a mask for the clamp).  Both kinds of file exist
// and nothing in them says which they are, so jl_cs picks one and the frontend
// tries the other when that fails and jl_low says there was a choice.
//
// Bytes: the one after an FF holds 7 bits, its top one 0; FF and then anything
// from 80 up is a marker.
//=============================================================================

struct jl_ctx  { sqword A; int B, C, N; };
struct jl_rctx { sqword A; int N, Nn; };

int  jl_maxval, jl_range, jl_qbpp, jl_limit, jl_t1, jl_t2, jl_t3, jl_reset;
int  jl_near, jl_qn;     // NEAR, and the quantiser step 2*NEAR+1
uint jl_mask;            // the clamp is a mask at jl_maxval (CharLS's, RESET not 64)
uint jl_cs;              // set by the frontend: read such a scan as CharLS does
uint jl_low;             // a scan's MAXVAL was below 2^P-1

jl_ctx  jl_c[365];
jl_rctx jl_r[2];
int   jl_ri;             // RUNindex, of the component being decoded
int   jl_rix[4];         // a line-interleaved scan has one per component
uint  jl_bad;            // a code past its limit, a run past its line, or no data

qword jl_cache;          // unread bits, jl_cb of them, at the bottom
int   jl_cb;
int   jl_pend;           // the byte after an FF, read already (-1: none)

static const byte* jl_J( void ) {
  static const byte J[32] = {0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,5,5,6,6,7,7,8,9,10,11,12,13,14,15};
  return J;
}
static int jl_log2c( int n ) { int x=0; while( n>(1<<x) ) x++; return x; }
static int jl_clampt( int i, int j, int mx ) { return ((i>mx) || (i<j)) ? j : i; }

// The scan's parameters (T.87 C.2.4.1.1): NEAR from the SOS, MAXVAL and the
// thresholds from the last LSE, or their defaults.  0 if T.87 has no such scan.
uint jl_params( void ) {
  int P,mx,rmx,t1,t2,t3,rs,f,n;
  P = data_precision; n = int(Ss);
  if( (P<2) || (P>16) ) return 0;
  mx = ls_maxval ? int(ls_maxval) : (1<<P)-1;
  if( (mx<1) || (mx>(1<<P)-1) ) return 0;
  if( (n<0) || (n>255) || (n>mx/2) ) return 0;
  if( mx>=128 ) {
    f = ((mx<4095 ? mx : 4095)+128)/256;
    t1 = jl_clampt( f*(3-2)+2+3*n,  n+1, mx );
    t2 = jl_clampt( f*(7-3)+3+5*n,  t1,  mx );
    t3 = jl_clampt( f*(21-4)+4+7*n, t2,  mx );
  } else {
    f = 256/(mx+1);
    t1 = jl_clampt( jmax( 2, 3/f+3*n ),  n+1, mx );
    t2 = jl_clampt( jmax( 3, 7/f+5*n ),  t1,  mx );
    t3 = jl_clampt( jmax( 4, 21/f+7*n ), t2,  mx );
  }
  if( ls_t1 ) { t1 = int(ls_t1); if( (t1<n+1) || (t1>mx) ) return 0; }
  if( ls_t2 ) { t2 = int(ls_t2); if( (t2<t1)  || (t2>mx) ) return 0; }
  if( ls_t3 ) { t3 = int(ls_t3); if( (t3<t2)  || (t3>mx) ) return 0; }
  if( (t2<t1) || (t3<t2) ) return 0;
  rs = ls_reset ? int(ls_reset) : 64;
  if( (rs<3) || (rs>jmax(mx,255)) ) return 0;

  jl_maxval = mx; jl_t1 = t1; jl_t2 = t2; jl_t3 = t3; jl_reset = rs;
  jl_near = n; jl_qn = 2*n+1;
  jl_mask = 0; rmx = mx;
  if( mx<(1<<P)-1 ) {
    jl_low = 1;
    if( jl_cs ) {
      rmx = (1<<P)-1;
      // CharLS has codecs of its own for RESET 64, but not for a sample-
      // interleaved scan of other than 3 or 4 components.
      if( (rs==64) && ((Se!=2) || (num_components==3) || (num_components==4)) ) jl_maxval = rmx;
      else jl_mask = 1;
    }
  }
  jl_range = (rmx+2*n)/jl_qn + 1;
  jl_qbpp  = jl_log2c( jl_range );
  f = jmax( 2, jl_log2c( rmx+1 ) );
  jl_limit = 2*(f + jmax( 8, f ));
  return 1;
}

// T.87 A.2.1, at the start of a scan and of every restart interval.
void jl_init( void ) {
  uint i;
  sqword a = jmax( 2, (jl_range+32)/64 );
  for( i=0; i<365; i++ ) { jl_c[i].A = a; jl_c[i].B = 0; jl_c[i].C = 0; jl_c[i].N = 1; }
  for( i=0; i<2; i++ )   { jl_r[i].A = a; jl_r[i].N = 1; jl_r[i].Nn = 0; }
  for( i=0; i<4; i++ ) jl_rix[i] = 0;
  jl_ri = 0;
}

int jl_q( int d ) {
  if( d<=-jl_t3 )  return -4;
  if( d<=-jl_t2 )  return -3;
  if( d<=-jl_t1 )  return -2;
  if( d<-jl_near ) return -1;
  if( d<=jl_near ) return 0;
  if( d<jl_t1 )    return 1;
  if( d<jl_t2 )    return 2;
  if( d<jl_t3 )    return 3;
  return 4;
}
int jl_grad( int a, int b, int c, int d ) { return (jl_q(d-b)*9 + jl_q(b-c))*9 + jl_q(c-a); }

static int jl_med( int a, int b, int c ) {
  int mx = a>b ? a : b, mn = a>b ? b : a;
  return c>=mx ? mn : c<=mn ? mx : a+b-c;
}
int jl_corr( int v ) {
  if( jl_mask ) return (v & jl_maxval)==v ? v : (v<0 ? 0 : jl_maxval);
  return v<0 ? 0 : v>jl_maxval ? jl_maxval : v;
}
int jl_fix( int v ) {
  if( v<-jl_near ) v += jl_range*jl_qn;
  else if( v>jl_maxval+jl_near ) v -= jl_range*jl_qn;
  return jl_corr( v );
}
static int jl_k( int n, sqword a ) {
  int k = 0;
  while( ((sqword(n)<<k)<a) && (k<32) ) k++;
  return k;
}

// ---- the bits ---------------------------------------------------------------

// One more byte of them; 0 at a marker or at the end of the input.
uint jl_load( void ) {
  uint b,b2;
  int sz = 8;
  if( e_marker || e_eof ) return 0;
  if( jl_pend>=0 ) { b = uint(jl_pend); jl_pend = -1; sz = 7; }
  else {
    b = get();
    if( b==uint(-1) ) { e_eof=1; return 0; }
    e_bytes++;
    if( b==0xFF ) {
      b2 = get();
      if( b2==uint(-1) ) { e_eof=1; return 0; }
      e_bytes++;
      if( b2>=0x80 ) {                       // a marker, after any fill bytes
        while( b2==0xFF ) {
          b2 = get();
          if( b2==uint(-1) ) { e_eof=1; return 0; }
          e_bytes++;
        }
        if( b2==0 ) return 0;                // FF FF 00 is neither data nor a marker
        e_marker = b2;
        return 0;
      }
      jl_pend = int(b2);
    }
  }
  jl_cache = (jl_cache<<sz) | b;
  jl_cb += sz;
  return 1;
}

// n bits, 0..32.  Past the data they are zeroes, and the scan is bad.
uint jl_read( int n ) {
  while( jl_cb<n ) {
    if( !jl_load() ) { e_short=1; jl_bad=1; jl_cache <<= (n-jl_cb); jl_cb = n; }
  }
  jl_cb -= n;
  return uint( (jl_cache>>jl_cb) & ((qword(1)<<n)-1) );
}

// How many zeroes come before the next 1, reading both; more than lim is bad.
int jl_zeros( int lim ) {
  int n = 0;
  while(1) {
    if( (jl_cb==0) && !jl_load() ) { e_short=1; jl_bad=1; return -1; }
    jl_cb--;
    if( (jl_cache>>jl_cb) & 1 ) return n;
    if( ++n>lim ) { jl_bad=1; return -1; }
  }
}

// A mapped error: Golomb with parameter k, its code no longer than limit.
int jl_value( int k, int limit ) {
  int lim,hi;
  qword v;
  lim = limit-jl_qbpp-1;
  if( lim<0 ) { jl_bad=1; return 0; }
  hi = jl_zeros( lim );
  if( hi<0 ) return 0;
  if( hi==lim ) return int( jl_read( jl_qbpp ) )+1;
  v = (qword(hi)<<k) + jl_read( k );
  if( v>qword(4)*qword(jl_range) ) { jl_bad=1; return 0; }
  return int(v);
}

// ---- the two modes ----------------------------------------------------------

// Regular mode: the sample of context qs with median pred.
int jl_regular( int qs, int pred ) {
  int sg = qs>>31;
  jl_ctx& c = jl_c[ (qs^sg)-sg ];
  int k = jl_k( c.N, c.A );
  int px = jl_corr( pred + ((c.C^sg)-sg) );
  int m = jl_value( k, jl_limit );
  int e = (m>>1) ^ -(m&1);
  if( (k==0) && (jl_near==0) && (2*c.B+c.N-1<0) ) e = ~e;    // T.87's other mapping

  c.A += e<0 ? -e : e;
  c.B += e*jl_qn;
  if( c.N==jl_reset ) { c.A >>= 1; c.B >>= 1; c.N >>= 1; }
  c.N++;
  if( c.B+c.N<=0 ) {
    c.B += c.N;
    if( c.B<=-c.N ) c.B = -c.N+1;
    if( c.C>-128 ) c.C--;
  } else if( c.B>0 ) {
    c.B -= c.N;
    if( c.B>0 ) c.B = 0;
    if( c.C<127 ) c.C++;
  }
  return jl_fix( px + ((e^sg)-sg)*jl_qn );
}

// A run's length, at most the rem samples left in the line.
int jl_runlen( int rem ) {
  const byte* J = jl_J();
  int idx = 0, cnt;
  while( jl_read(1) ) {
    cnt = 1<<J[jl_ri];
    if( cnt>rem-idx ) cnt = rem-idx;
    idx += cnt;
    if( (cnt==(1<<J[jl_ri])) && (jl_ri<31) ) jl_ri++;
    if( (idx==rem) || jl_bad ) break;
  }
  if( (idx!=rem) && J[jl_ri] ) idx += int( jl_read( J[jl_ri] ) );
  if( idx>rem ) { jl_bad=1; idx=rem; }
  return idx;
}

// The error of the sample that ends a run, in the context of type rit.
int jl_ri_err( int rit ) {
  jl_rctx& c = jl_r[rit];
  int k  = jl_k( c.N, c.A + sqword( (c.N>>1)*rit ) );
  int em = jl_value( k, jl_limit-jl_J()[jl_ri]-1 );
  int tp = em+rit, map = tp&1, a = (tp+map)>>1;
  int e  = (((k!=0) || (2*c.Nn>=c.N)) == (map!=0)) ? -a : a;
  if( e<0 ) c.Nn++;
  c.A += (em+1-rit)>>1;
  if( c.N==jl_reset ) { c.A >>= 1; c.N >>= 1; c.Nn >>= 1; }
  c.N++;
  return e;
}

// ---- lines ------------------------------------------------------------------
// Each has a sample before it and one after: Ra of the first is the one above
// it, Rc the first Ra of the line above, Rd of the last its Rb.

void jl_line( int* cur, int* prev, int X ) {
  int x,n,a,b,qs;
  prev[X] = prev[X-1]; cur[-1] = prev[0];
  for( x=0; (x<X) && !jl_bad; ) {
    a = cur[x-1]; b = prev[x];
    qs = jl_grad( a, b, prev[x-1], prev[x+1] );
    if( qs ) { cur[x] = jl_regular( qs, jl_med(a,b,prev[x-1]) ); x++; continue; }
    for( n=jl_runlen(X-x); n>0; n-- ) cur[x++] = a;
    if( x==X ) break;
    b = prev[x];
    if( (a-b<=jl_near) && (b-a<=jl_near) ) cur[x] = jl_fix( a + jl_ri_err(1)*jl_qn );
    else cur[x] = jl_fix( b + jl_ri_err(0)*(b>a ? 1 : -1)*jl_qn );
    if( jl_ri>0 ) jl_ri--;
    x++;
  }
}

// n components a sample at a time: a run only where all of them would run.
void jl_line_n( int** cur, int** prev, int n, int X ) {
  int x,i,m,j,all,qs[4],a[4],b;
  for( i=0; i<n; i++ ) { prev[i][X] = prev[i][X-1]; cur[i][-1] = prev[i][0]; }
  for( x=0; (x<X) && !jl_bad; ) {
    all = 1;
    for( i=0; i<n; i++ ) {
      a[i] = cur[i][x-1];
      qs[i] = jl_grad( a[i], prev[i][x], prev[i][x-1], prev[i][x+1] );
      if( qs[i] ) all = 0;
    }
    if( !all ) {
      for( i=0; i<n; i++ ) cur[i][x] = jl_regular( qs[i], jl_med( a[i], prev[i][x], prev[i][x-1] ) );
      x++;
      continue;
    }
    m = jl_runlen( X-x );
    for( i=0; i<n; i++ ) for( j=0; j<m; j++ ) cur[i][x+j] = a[i];
    x += m;
    if( x==X ) break;
    for( i=0; i<n; i++ ) {
      b = prev[i][x];
      cur[i][x] = jl_fix( b + jl_ri_err(0)*(b<a[i] ? -1 : 1)*jl_qn );
    }
    if( jl_ri>0 ) jl_ri--;
    x++;
  }
}

// ---- the scan ---------------------------------------------------------------

// On to the marker that ends the interval.  What is before it -- pad bits, and
// CharLS's zero byte after a last FF -- says nothing.
void jl_skip( void ) {
  uint c;
  jl_cache = 0; jl_cb = 0; jl_pend = -1;
  while( !e_marker && !e_eof ) {
    c = get();
    if( c==uint(-1) ) { e_eof=1; break; }
    e_bytes++;
    if( c!=0xFF ) continue;
    do {
      c = get();
      if( c==uint(-1) ) { e_eof=1; break; }
      e_bytes++;
    } while( c==0xFF );
    if( !e_eof && (c>=0x80) ) e_marker = c;
  }
}

uint jl_scan( void ) {
  uint  ns,ri,i,ok;
  int   X,y;
  int*  buf;
  int*  L[4][2];
  int*  cur[4];
  int*  prev[4];
  size_t W;

  ns = uint(comps_in_scan); ri = uint(restart_interval);
  X  = int(image_width);
  W  = size_t(X)+2;
  buf = (int*)calloc( size_t(ns)*2*W, sizeof(int) );
  if( buf==0 ) return 0;
  for( i=0; i<ns; i++ ) { L[i][0] = buf+(2*i)*W+1; L[i][1] = buf+(2*i+1)*W+1; }

  jl_init();
  CF( cf_scan(); )
  ok = 1;
  for( y=0; uint(y)<image_height; y++ ) {
    // T.87 D.2.4: an MCU is a line, so an interval is that many of them, and
    // the next one starts as the scan did.
    if( ri && y && (uint(y)%ri==0) ) {
      jl_skip();
      if( e_marker != uint(M_RST0) + (n_rst_seen&7) ) { ok=0; break; }
      e_marker = 0; n_rst_seen++;
      jl_init();
      memset( buf, 0, size_t(ns)*2*W*sizeof(int) );
    }
    for( i=0; i<ns; i++ ) { cur[i] = L[i][y&1]; prev[i] = L[i][(y&1)^1]; }
    if( Se==2 ) jl_line_n( cur, prev, int(ns), X );
    else {
      for( i=0; (i<ns) && !jl_bad; i++ ) {
        jl_ri = jl_rix[i];
        jl_line( cur[i], prev[i], X );
        jl_rix[i] = jl_ri;
      }
    }
    if( jl_bad ) { ok=0; break; }
    CF( for( i=0; i<ns; i++ ) cf_line( i, uint(y), cur[i], uint(X) ); )
    e_mcus++; e_blocks += uint(X)*ns;
  }
  free( buf );
  return ok;
}

// decode_scan() for a JPEG-LS frame.  Same contract: the marker that ended the
// scan, or 0 at the end of the input.
uint decode_scan_ls( void ) {
  bits_init();
  e_bytes = 0; e_blocks = 0; e_mcus = 0; n_rst_seen = 0; e_resync = 0;
  e_pad = 0; e_badcode = 0; ar_dead = 0;
  jl_cache = 0; jl_cb = 0; jl_pend = -1; jl_bad = 0;
  e_scan_ok = per_scan_setup() && jl_params() && jl_scan();
  jl_skip();
  n_scan_dec++;
  if( e_scan_ok==0 ) { pjpg_warn( "JPEG-LS data did not decode" ); n_scan_bad++; }
  pf( "  scan %u: JPEG-LS, interleave %u, %u samples, %u entropy bytes%s\n",
      n_scan_dec, Se, e_blocks, e_bytes, e_scan_ok ? "" : "  [INCOMPLETE]" );
  return e_eof ? 0 : e_marker;
}
