//=============================================================================
// (pjpg) JPEG-LS scans (ITU-T T.87), lossless (NEAR 0) or, since archive
// version 18, near-lossless (NEAR up to 255 and MAXVAL / 2): the decoder
// (into the capture's planes, a sample a short) and the encoder (from them,
// through the scan writer's host), one codec for both, as CharLS codes them
// (its DoLine, DoRegular, DoRunMode). A sample's gradients Rd - Rb, Rb - Rc,
// Rc - Ra quantized by T1..T3 make one of 365 contexts, its sign folded;
// the median of Ra, Rb, Rc corrected by the context's bias C predicts it,
// the error (modulo the range) mapped and Golomb-coded with k from the
// context's A and N, the code's length limited (LIMIT). Where the gradients
// are all 0 a run of Ra is coded (by RUNindex, J), and the sample that ends
// it in one of two contexts of its own. Line interleaved scans share the
// contexts and keep a RUNindex per component; sample interleaved ones code
// a pixel's components in turn and run where all of them would (CharLS's
// DoLine for triplets). Each line: Ra of its first sample the one above,
// Rc of it the line above's first sample's Ra, Rd of its last sample Rb;
// above the first line zeros.
//
// MAXVAL below 2^P - 1 (an LSE's; version 76): T.87 takes RANGE, LIMIT and
// the samples' clamp from it; CharLS (jls_codec_factory::create_codec())
// does not. With RESET 64 its codecs are 2^P - 1's throughout (the LSE's
// MAXVAL only its thresholds' defaults), with another RESET its RANGE and
// LIMIT are 2^P - 1's, MAXVAL the clamp's, a mask (a value with a bit
// MAXVAL lacks becomes MAXVAL: default_traits::correct_prediction()). The
// compressor tries T.87's way first (jl_cs 0), the archive says which.
//
// Restart intervals (version 73; T.87 D.2.4: an MCU a line, of the
// component, or of each in an interleaved scan, every sampling factor 1):
// after each interval's last line the data is padded to the byte (the bits
// logged, as at the scan's end), the bytes before the marker (CharLS a zero
// byte after a last 0xFF) the host's, as a scan's tail, then RSTm; the next
// interval starts as the scan did (A.2.1's variables, RUNindex, the line
// above zeros), as CharLS decodes it.
//
// Near-lossless (NEAR > 0): the gradients within NEAR count as 0; an error
// is quantized to Q = 2 NEAR + 1 steps (its range RANGE of them), its
// sample reconstructed as the prediction plus that many steps (wrapped,
// clamped), the bias's B adding steps * Q, and k 0 keeps the one mapping;
// a run's interruption is of the first type where Ra and Rb are within
// NEAR. The encoder takes the samples reconstructed (the decoder's, as
// captured): each comes again from the same step (within NEAR of the
// prediction plus it), and a run's samples are its Ra exactly, the
// interruption's not, so a run ends where it ended.
//
// Bytes: after 0xFF the next byte holds 7 bits (its top one 0); 0xFF then a
// byte from 0x80 up is a marker. The padding bits of the last byte go
// through the side log as a Huffman scan's; what follows them before the
// marker (CharLS a zero byte after a last 0xFF) is the scan's tail.
// Included in struct pjpg (from entropy.inc, after jwrite.inc).
//=============================================================================

struct jl_ctx { sqword A; int B, C, N; };
struct jl_rctx { sqword A; int N, Nn; };
int jl_maxval, jl_range, jl_qbpp, jl_limit, jl_t1, jl_t2, jl_t3, jl_reset;
int jl_near, jl_qn;   // NEAR, and Q = 2 NEAR + 1
int jl_rmx;           // the MAXVAL RANGE and LIMIT are of (CharLS's 2^P - 1)
uint jl_mask;         // the clamp a mask at jl_maxval (CharLS's, RESET not 64)
uint jl_cs;           // version 76: a MAXVAL below 2^P - 1 coded as CharLS codes it
uint jl_low;          // a scan's MAXVAL below 2^P - 1 seen (since parser_reset())
jl_ctx jl_c[365];
jl_rctx jl_r[2];
int jl_ri;            // RUNindex (of the component being coded)
int jl_rix[4];        // a line interleaved scan's, per component
uint jl_bad;          // the decoder: a code past its limit, a run past its line
qword jl_cache;       // the decoder's bits: jl_cb of them, the last byte's
int jl_cb;
int jl_pend;          // the byte after a 0xFF, read ahead (-1: none)
uint jl_ff;           // the encoder: the last byte written was 0xFF
uint jl_rsn;          // the restart markers read or written in the scan

static const byte* jl_J( void ) {
  static const byte J[32] = {0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,5,5,6,6,7,7,8,9,10,11,12,13,14,15};
  return J;
}
static int jl_log2c( int n ) { int x = 0; while( n > (1<<x) ) x++; return x; }
static int jl_clampt( int i, int j, int mx ) { return (i>mx || i<j) ? j : i; }

// the scan's parameters (T.87 C.2.4.1.1): NEAR (the SOS's), MAXVAL and the
// thresholds the last LSE gave, or their defaults (CharLS's way with
// jl_cs); 0 if they are not T.87's
uint jl_params( void ) {
  int P = data_precision, mx, t1, t2, t3, rs, f, n = int(Ss);
  if( (P<2) || (P>16) ) return 0;
  mx = ls_maxval ? int(ls_maxval) : (1<<P) - 1;
  if( (mx<1) || (mx>(1<<P)-1) ) return 0;
  if( (n<0) || (n>255) || (n>mx/2) ) return 0;
  if( mx>=128 ) {
    f = ((mx<4095 ? mx : 4095) + 128) / 256;
    t1 = jl_clampt( f*(3-2) + 2 + 3*n, n + 1, mx );
    t2 = jl_clampt( f*(7-3) + 3 + 5*n, t1, mx );
    t3 = jl_clampt( f*(21-4) + 4 + 7*n, t2, mx );
  } else {
    f = 256 / (mx + 1);
    t1 = jl_clampt( 3/f + 3*n>2 ? 3/f + 3*n : 2, n + 1, mx );
    t2 = jl_clampt( 7/f + 5*n>3 ? 7/f + 5*n : 3, t1, mx );
    t3 = jl_clampt( 21/f + 7*n>4 ? 21/f + 7*n : 4, t2, mx );
  }
  if( ls_t1 ) { if( (int(ls_t1)<n+1) || (int(ls_t1)>mx) ) return 0; t1 = int(ls_t1); }
  if( ls_t2 ) { if( (int(ls_t2)<t1) || (int(ls_t2)>mx) ) return 0; t2 = int(ls_t2); }
  if( ls_t3 ) { if( (int(ls_t3)<t2) || (int(ls_t3)>mx) ) return 0; t3 = int(ls_t3); }
  if( (t2<t1) || (t3<t2) ) return 0;
  rs = ls_reset ? int(ls_reset) : 64;
  if( (rs<3) || (rs>(mx>255 ? mx : 255)) ) return 0;
  jl_maxval = mx; jl_t1 = t1; jl_t2 = t2; jl_t3 = t3; jl_reset = rs;
  jl_near = n; jl_qn = 2*n + 1;
  jl_rmx = mx; jl_mask = 0;
  if( mx < (1<<P) - 1 ) {
    jl_low = 1;
    if( jl_cs ) {
      jl_rmx = (1<<P) - 1;
      // (CharLS's codecs of 2^P - 1: RESET 64, but not a sample
      // interleaved scan of other than 3 or 4 components)
      if( (rs==64) && ((Se!=2) || (num_components==3) || (num_components==4)) ) jl_maxval = jl_rmx;
      else jl_mask = 1;
    }
  }
  jl_range = (jl_rmx + 2*n) / jl_qn + 1;
  jl_qbpp = jl_log2c( jl_range );
  f = jl_log2c( jl_rmx + 1 ); if( f<2 ) f = 2;
  jl_limit = 2*(f + (f>8 ? f : 8));
  return 1;
}

void jl_init( void ) {
  uint i;
  sqword a = (jl_range + 32) / 64; if( a<2 ) a = 2;
  for( i=0; i<365; i++ ) { jl_c[i].A = a; jl_c[i].B = 0; jl_c[i].C = 0; jl_c[i].N = 1; }
  for( i=0; i<2; i++ ) { jl_r[i].A = a; jl_r[i].N = 1; jl_r[i].Nn = 0; }
  jl_ri = 0;
  for( i=0; i<4; i++ ) jl_rix[i] = 0;
}

int jl_q( int d ) const {
  if( d<=-jl_t3 ) return -4;
  if( d<=-jl_t2 ) return -3;
  if( d<=-jl_t1 ) return -2;
  if( d<-jl_near ) return -1;
  if( d<=jl_near ) return 0;
  if( d<jl_t1 ) return 1;
  if( d<jl_t2 ) return 2;
  if( d<jl_t3 ) return 3;
  return 4;
}
static int jl_med( int a, int b, int c ) {
  int mx = a>b ? a : b, mn = a>b ? b : a;
  if( c>=mx ) return mn;
  if( c<=mn ) return mx;
  return a + b - c;
}
int jl_corr( int v ) const {
  if( jl_mask ) return (v & jl_maxval)==v ? v : (~(v>>31)) & jl_maxval;
  return v<0 ? 0 : v>jl_maxval ? jl_maxval : v;
}
int jl_fix( int v ) const {
  if( v<-jl_near ) v += jl_range*jl_qn;
  else if( v>jl_maxval+jl_near ) v -= jl_range*jl_qn;
  return jl_corr( v );
}
// an error quantized: the steps of Q nearest it
int jl_quant( int e ) const { return e>0 ? (e + jl_near) / jl_qn : -((jl_near - e) / jl_qn); }
int jl_mod( int e ) const {
  if( e<0 ) e += jl_range;
  if( e>=(jl_range+1)/2 ) e -= jl_range;
  return e;
}
static int jl_k( int n, sqword a ) {
  int k = 0;
  while( (sqword(n)<<k) < a && k<32 ) k++;
  return k;
}

// ---- the decoder's bits
// a byte more of them (7 after 0xFF); 0 at a marker or the input's end
uint jl_load( void ) {
  uint b, b2;
  int sz = 8;
  if( e_marker || e_eof ) return 0;
  if( jl_pend>=0 ) { b = uint(jl_pend); jl_pend = -1; sz = 7; }
  else {
    b = get();
    if( b==uint(-1) ) { e_eof = 1; return 0; }
    e_bytes++;
    if( b==0xFF ) {
      b2 = get();
      if( b2==uint(-1) ) { e_eof = 1; return 0; }
      e_bytes++;
      if( b2>=0x80 ) {   // a marker (after fill bytes)
        while( b2==0xFF ) {
          b2 = get();
          if( b2==uint(-1) ) { e_eof = 1; return 0; }
          e_bytes++;
        }
        if( b2==0 ) { e_eof = 1; return 0; }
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
// n (0..32) bits; past the data zeros, and the scan bad
uint jl_read( int n ) {
  while( jl_cb<n ) {
    if( !jl_load() ) { e_short = 1; jl_bad = 1; jl_cache <<= (n - jl_cb); jl_cb = n; }
  }
  jl_cb -= n;
  return uint( (jl_cache >> jl_cb) & ((qword(1)<<n) - 1) );
}
// the zeros before the next 1 (both read); -1 past lim of them
int jl_zeros( int lim ) {
  int n = 0, p;
  for(;;) {
    if( jl_cb==0 && !jl_load() ) { e_short = 1; jl_bad = 1; return -1; }
    qword t = jl_cache & ((qword(1)<<jl_cb) - 1);
    if( t==0 ) { n += jl_cb; jl_cb = 0; if( n>lim ) { jl_bad = 1; return -1; } continue; }
    p = 63 - __builtin_clzll( t );
    n += jl_cb - 1 - p; jl_cb = p;
    if( n>lim ) { jl_bad = 1; return -1; }
    return n;
  }
}
// a mapped error, Golomb-coded with k, its code's length limited
int jl_dec_val( int k, int limit ) {
  int lim = limit - jl_qbpp - 1, hi;
  qword v;
  if( lim<0 ) { jl_bad = 1; return 0; }
  hi = jl_zeros( lim );
  if( hi<0 ) return 0;
  if( hi==lim ) return int( jl_read( jl_qbpp ) ) + 1;
  v = (qword(hi)<<k) + jl_read( k );
  if( v > qword(4)*jl_range ) { jl_bad = 1; return 0; }
  return int(v);
}

// ---- the encoder's bits (w_acc, w_nbits, w_err: jwrite.inc's)
template<class H> void jw_put( H& h, uint v, int n ) {
  int cap;
  if( n<=0 ) return;
  w_acc = (w_acc<<n) | (qword(v) & ((qword(1)<<n) - 1));
  w_nbits += uint(n);
  for(;;) {
    cap = jl_ff ? 7 : 8;
    if( int(w_nbits)<cap ) break;
    byte b = byte( (w_acc >> (w_nbits - uint(cap))) & ((1u<<cap) - 1) );
    h.put( b );
    jl_ff = b==0xFF;
    w_nbits -= uint(cap);
  }
}
template<class H> void jw_zeros( H& h, int n ) {
  while( n>16 ) { jw_put( h, 0, 16 ); n -= 16; }
  jw_put( h, 0, n );
}
template<class H> void jl_enc_val( H& h, int k, int m, int limit ) {
  int lim = limit - jl_qbpp - 1, hi = m>>k;
  if( (m<0) || (lim<0) ) { w_err = 1; return; }
  if( hi<lim ) {
    jw_zeros( h, hi );
    jw_put( h, 1, 1 );
    if( k>16 ) { jw_put( h, uint(m>>16), k - 16 ); jw_put( h, uint(m), 16 ); }
    else jw_put( h, uint(m), k );
    return;
  }
  jw_zeros( h, lim );
  jw_put( h, 1, 1 );
  jw_put( h, uint(m - 1), jl_qbpp );
}

// ---- the modes
void jl_upd( jl_ctx& c, int e ) {
  c.A += e<0 ? -e : e;
  c.B += e*jl_qn;
  if( c.N==jl_reset ) { c.A >>= 1; c.B >>= 1; c.N >>= 1; }
  c.N++;
  if( c.B + c.N <= 0 ) {
    c.B += c.N;
    if( c.B <= -c.N ) c.B = -c.N + 1;
    if( c.C > -128 ) c.C--;
  } else if( c.B > 0 ) {
    c.B -= c.N;
    if( c.B > 0 ) c.B = 0;
    if( c.C < 127 ) c.C++;
  }
}
// regular mode: sample x (encoding) of context qs, the median pred; the
// sample (decoded or reconstructed)
template<int DEC, class H> int jl_reg( H& h, int qs, int x, int pred ) {
  const int sg = qs>>31;
  jl_ctx& c = jl_c[ (qs ^ sg) - sg ];
  const int k = jl_k( c.N, c.A );
  const int px = jl_corr( pred + ((c.C ^ sg) - sg) );
  const int flip = (k==0) && !jl_near && (2*c.B + c.N - 1 < 0);   // T.87's other mapping
  int e;
  if constexpr( DEC ) {
    int m = jl_dec_val( k, jl_limit );
    e = (m>>1) ^ -(m & 1);
    if( flip ) e = ~e;
  } else {
    e = jl_mod( jl_quant( ((x - px) ^ sg) - sg ) );
    int ee = flip ? ~e : e;
    jl_enc_val( h, k, (ee>>30) ^ (2*ee), jl_limit );
  }
  jl_upd( c, e );
  return jl_fix( px + ((e ^ sg) - sg)*jl_qn );
}
// a run's length (rem samples left in the line): decoded, or coded (n,
// to the line's end eol)
int jl_dec_run( int rem ) {
  const byte* J = jl_J();
  int idx = 0, cnt;
  while( jl_read( 1 ) ) {
    cnt = 1<<J[jl_ri];
    if( cnt>rem-idx ) cnt = rem - idx;
    idx += cnt;
    if( (cnt==(1<<J[jl_ri])) && (jl_ri<31) ) jl_ri++;
    if( (idx==rem) || jl_bad ) break;
  }
  if( (idx!=rem) && J[jl_ri] ) idx += int( jl_read( J[jl_ri] ) );
  if( idx>rem ) { jl_bad = 1; idx = rem; }
  return idx;
}
template<class H> void jl_enc_run( H& h, int n, int eol ) {
  const byte* J = jl_J();
  while( n >= (1<<J[jl_ri]) ) {
    jw_put( h, 1, 1 );
    n -= 1<<J[jl_ri];
    if( jl_ri<31 ) jl_ri++;
  }
  if( eol ) { if( n ) jw_put( h, 1, 1 ); }
  else jw_put( h, uint(n), J[jl_ri] + 1 );   // a 0, then what is left
}
// the error of a run's interruption, in context c of type rit
template<int DEC, class H> int jl_ri_err( H& h, jl_rctx& c, int rit, int e ) {
  const int k = jl_k( c.N, c.A + sqword( (c.N>>1)*rit ) );
  const int lim = jl_limit - jl_J()[jl_ri] - 1;
  int em;
  if constexpr( DEC ) {
    em = jl_dec_val( k, lim );
    int tp = em + rit, map = tp & 1, a = (tp + map) >> 1;
    e = ((k!=0 || 2*c.Nn >= c.N) == (map!=0)) ? -a : a;
  } else {
    int map = (k==0 && e>0 && 2*c.Nn < c.N) || (e<0 && 2*c.Nn >= c.N) || (e<0 && k!=0);
    em = 2*(e<0 ? -e : e) - rit - map;
    jl_enc_val( h, k, em, lim );
  }
  if( e<0 ) c.Nn++;
  c.A += (em + 1 - rit) >> 1;
  if( c.N==jl_reset ) { c.A >>= 1; c.N >>= 1; c.Nn >>= 1; }
  c.N++;
  return e;
}
template<int DEC, class H> int jl_ri_pix( H& h, int x, int Ra, int Rb ) {
  int e = 0, s;
  if( (Ra-Rb<=jl_near) && (Rb-Ra<=jl_near) ) {
    if( !DEC ) e = jl_mod( jl_quant( x - Ra ) );
    e = jl_ri_err<DEC>( h, jl_r[1], 1, e );
    return jl_fix( Ra + e*jl_qn );
  }
  s = Rb>Ra ? 1 : -1;
  if( !DEC ) e = jl_mod( jl_quant( (x - Rb)*s ) );
  e = jl_ri_err<DEC>( h, jl_r[0], 0, e );
  return jl_fix( Rb + e*s*jl_qn );
}
// a run from x0 in a line of X; the samples it took (its interruption too)
template<int DEC, class H> int jl_run( H& h, int* cur, const int* prev, int x0, int X ) {
  const int Ra = cur[x0-1], rem = X - x0;
  int n = 0, x;
  if constexpr( DEC ) {
    n = jl_dec_run( rem );
    for( x=0; x<n; x++ ) cur[x0+x] = Ra;
  } else {
    while( cur[x0+n]==Ra ) { n++; if( n==rem ) break; }
    jl_enc_run( h, n, n==rem );
  }
  if( n==rem ) return n;
  x = x0 + n;
  cur[x] = jl_ri_pix<DEC>( h, cur[x], Ra, prev[x] );
  if( jl_ri>0 ) jl_ri--;
  return n + 1;
}
// a line of one component
template<int DEC, class H> void jl_line( H& h, int* cur, int* prev, int X ) {
  int x = 0, Ra, Rb, Rc, Rd, qs;
  prev[X] = prev[X-1];
  cur[-1] = prev[0];
  Rb = prev[-1]; Rd = prev[0];
  while( x<X ) {
    Ra = cur[x-1]; Rc = Rb; Rb = Rd; Rd = prev[x+1];
    qs = (jl_q(Rd - Rb)*9 + jl_q(Rb - Rc))*9 + jl_q(Rc - Ra);
    if( qs ) { cur[x] = jl_reg<DEC>( h, qs, cur[x], jl_med( Ra, Rb, Rc ) ); x++; }
    else { x += jl_run<DEC>( h, cur, prev, x, X ); Rb = prev[x-1]; Rd = prev[x]; }
    if( jl_bad || w_err ) return;
  }
}
// a line of n components, sample interleaved
template<int DEC, class H> void jl_line_n( H& h, int** cur, int** prev, int n, int X ) {
  int x = 0, i, all, qs[4], Ra[4], m, rem, e, s;
  for( i=0; i<n; i++ ) { prev[i][X] = prev[i][X-1]; cur[i][-1] = prev[i][0]; }
  while( x<X ) {
    all = 1;
    for( i=0; i<n; i++ ) {
      const int a = cur[i][x-1], b = prev[i][x], c = prev[i][x-1], d = prev[i][x+1];
      qs[i] = (jl_q(d - b)*9 + jl_q(b - c))*9 + jl_q(c - a);
      all &= qs[i]==0;
    }
    if( !all ) {
      for( i=0; i<n; i++ ) cur[i][x] = jl_reg<DEC>( h, qs[i], cur[i][x], jl_med( cur[i][x-1], prev[i][x], prev[i][x-1] ) );
      x++;
    } else {
      rem = X - x; m = 0;
      for( i=0; i<n; i++ ) Ra[i] = cur[i][x-1];
      if constexpr( DEC ) {
        m = jl_dec_run( rem );
        for( i=0; i<n; i++ ) for( int j=0; j<m; j++ ) cur[i][x+j] = Ra[i];
      } else {
        for(;;) {
          for( i=0; i<n && cur[i][x+m]==Ra[i]; i++ ) {}
          if( i<n ) break;
          m++;
          if( m==rem ) break;
        }
        jl_enc_run( h, m, m==rem );
      }
      x += m;
      if( m<rem ) {   // the interruption: each component from Rb (CharLS's triplets)
        for( i=0; i<n; i++ ) {
          const int b = prev[i][x];
          s = b<Ra[i] ? -1 : 1;
          e = DEC ? 0 : jl_mod( jl_quant( s*(cur[i][x] - b) ) );
          e = jl_ri_err<DEC>( h, jl_r[0], 0, e );
          cur[i][x] = jl_fix( b + e*s*jl_qn );
        }
        if( jl_ri>0 ) jl_ri--;
        x++;
      }
    }
    if( jl_bad || w_err ) return;
  }
}

// on to the marker after the data (decoding): the bytes past the padding
// (the read-ahead byte after a 0xFF one of them)
void jl_skip( void ) {
  uint c;
  if( jl_pend>=0 ) jl_pend = -1;
  while( !e_marker && !e_eof ) {
    c = get();
    if( c==uint(-1) ) { e_eof = 1; break; }
    e_bytes++;
    if( c!=0xFF ) continue;
    c = get();
    if( c==uint(-1) ) { e_eof = 1; break; }
    e_bytes++;
    if( c<0x80 ) continue;
    while( c==0xFF ) {
      c = get();
      if( c==uint(-1) ) { e_eof = 1; break; }
      e_bytes++;
    }
    if( e_eof ) break;
    if( c==0 ) continue;
    e_marker = c;
  }
}
// a restart (decoding, version 73): the interval's padding bits (logged),
// on to its marker, which must be the next RSTm; 1 if it is
uint jl_restart( void ) {
  const uint pad = uint( jl_cache & ((qword(1)<<jl_cb) - 1) );
  if( f_capture ) slog_push( pad );
  jl_skip();
  jl_cache = 0; jl_cb = 0; jl_pend = -1;
  if( e_marker!=M_RST0 + (jl_rsn & 7) ) return 0;
  e_marker = 0; n_rst_seen++; jl_rsn++;
  return 1;
}
// a restart (encoding): the padding, the bytes before the marker, its fill
// bytes and the marker
template<class H> void jw_restart( H& h ) {
  const uint n = w_nbits ? (jl_ff ? 7u : 8u) - w_nbits : 0;
  const uint v = h.pad( n );
  jw_put( h, v, int(n) );
  h.itail();
  for( uint f=h.rst(); f; f-- ) h.put( 0xFF );
  h.put( 0xFF );
  h.put( byte(M_RST0 + (jl_rsn & 7)) );
  jl_rsn++;
  jl_ff = 0; w_nbits = 0;
}

// the scan's samples: decoded (DEC; into the planes when capturing) or
// encoded from the planes; 1 if whole. Cut short (capturing, the input
// ending inside the scan's data): the lines read before the one that ran
// out of bits, e_cut_mcus their samples; encoding a cut scan (w_cut), those
template<int DEC, class H> uint jl_scan( H& h ) {
  const uint ns = uint(comps_in_scan), ilv = Se, ri = uint(restart_interval);
  const int X = int(image_width), Y = int(image_height);
  uint i, ok = 1;
  int y, x, Ye = Y;
  if( (ns<1) || (ns>4) || (X<1) || (Y<1) ) return 0;
  const uint cutting = DEC && f_capture && f_cut && (MCUs_per_row==uint(X));
  if constexpr( !DEC ) if( w_cut ) {
    const uint k = w_cut - 1;
    if( (MCUs_per_row!=uint(X)) || (k % uint(X)) || (k / uint(X) > uint(Y)) ) return 0;
    Ye = int( k / uint(X) );
  }
  const size_t W = size_t(X) + 2;
  int* buf = (int*)calloc( size_t(ns)*2*W, sizeof(int) );
  if( buf==0 ) { pjpg_fw::mem_short_ = true; return 0; }
  int* L[4][2];
  word* P[4];
  size_t st[4];
  for( i=0; i<ns; i++ ) {
    uint c = cs_cmp[i];
    L[i][0] = buf + (2*i)*W + 1; L[i][1] = buf + (2*i + 1)*W + 1;
    P[i] = 0; st[i] = 0;
    if( (!DEC || f_capture) && (c<4) && cpl[c] && (uint(X)<=cpw[c]) && (uint(Y)<=cph[c]) ) P[i] = (word*)cpl[c], st[i] = cpw[c];
    if( (!DEC || f_capture) && !P[i] ) ok = 0;
  }
  jl_init();
  jl_rsn = 0;
  qword lat = 0;   // (decoding: the input's position at the line's start)
  uint sl0 = 0;    // (the side log before the interval's restart)
  for( y=0; ok && y<Ye; y++ ) {
    int* cur[4]; int* prev[4];
    if constexpr( DEC ) lat = at(), sl0 = slog_n;
    if( ri && y && !(uint(y) % ri) ) {   // a restart
      if constexpr( DEC ) {
        if( !jl_restart() ) {
          // (the input ended before the marker: cut before the interval)
          if( cutting && e_eof && !e_marker ) { slog_n = sl0; e_cut = 1; e_cut_mcus = uint(y)*uint(X); break; }
          if( !e_bad_at ) e_bad_at = lat;
          ok = 0; break;
        }
      } else {
        jw_restart( h );
        if( w_err ) { ok = 0; break; }
      }
      jl_init();
      memset( buf, 0, size_t(ns)*2*W*sizeof(int) );
    }
    for( i=0; i<ns; i++ ) {
      cur[i] = L[i][y & 1]; prev[i] = L[i][(y & 1) ^ 1];
      if constexpr( !DEC ) { const word* r = P[i] + size_t(y)*st[i]; for( x=0; x<X; x++ ) cur[i][x] = r[x]; }
    }
    if( ilv==2 ) jl_line_n<DEC>( h, cur, prev, int(ns), X );
    else
      for( i=0; i<ns && !jl_bad && !w_err; i++ ) {
        jl_ri = jl_rix[i];
        jl_line<DEC>( h, cur[i], prev[i], X );
        jl_rix[i] = jl_ri;
      }
    if constexpr( DEC ) {
      // the line read past the input's end: cut before it (and before the
      // restart it starts an interval after)
      if( cutting && e_short && e_eof && !e_marker ) { slog_n = sl0; e_cut = 1; e_cut_mcus = uint(y)*uint(X); break; }
    }
    if( jl_bad || w_err ) ok = 0;
    if constexpr( DEC ) {
      // (bad data: the input cut there would end the scan before this line)
      if( !ok && !e_bad_at ) e_bad_at = lat;
      if( ok && P[0] )
        for( i=0; i<ns; i++ ) { word* r = P[i] + size_t(y)*st[i]; for( x=0; x<X; x++ ) r[x] = word( cur[i][x] ); }
      e_blocks += uint(X)*ns;
    }
  }
  free( buf );
  return ok;
}

struct jl_nohost { int ph; void put( byte ) {} uint pad( uint ) { return 0; } void tail( void ) {} void itail( void ) {} uint rst( void ) { return 0; } };

// the scan after the SOS just parsed, decoded (entropy.inc's decode_scan()
// for a JPEG-LS frame): the marker that ended it, 0 at the input's end
uint decode_scan_ls( void ) {
  bits_init();
  e_bytes = 0; e_blocks = 0; e_mcus = 0; n_rst_seen = 0; e_resync = 0;
  e_scan_ok = 1; e_cut = 0; e_cut_mcus = 0; e_pad = 0; e_bad_at = 0;
  jl_cache = 0; jl_cb = 0; jl_pend = -1; jl_bad = 0; w_err = 0;
  if( !per_scan_setup() || !jl_params() ) e_scan_ok = 0;
  else if( f_capture && !cap_scan_begin() ) e_scan_ok = 0;
  else {
    jl_nohost h; h.ph = 0;
    if( !jl_scan<1>( h ) ) e_scan_ok = 0;
  }
  // the padding bits: the rest of the byte the last code ended in (not of
  // a cut scan: the tail holds them)
  const uint pad = uint( jl_cache & ((qword(1)<<jl_cb) - 1) );
  // on to the marker (the bytes past the padding: the tail)
  jl_skip();
  // every line whole, and the input ended before a marker: cut after them
  if( e_scan_ok && f_capture && f_cut && !e_cut && !e_short && e_eof && !e_marker && (MCUs_per_row==image_width) ) {
    e_cut = 1; e_cut_mcus = uint(image_width) * uint(image_height);
  }
  if( e_scan_ok && f_capture && !e_cut ) slog_push( pad );
  if( e_short && !e_cut ) e_scan_ok = 0;
  n_scan_dec++;
  if( e_scan_ok==0 ) n_scan_bad++;
  pf( "  scan %u: JPEG-LS, interleave %u, %u samples, %u entropy bytes%s%s\n", n_scan_dec, Se, e_blocks, e_bytes,
      e_scan_ok ? "" : "  [INCOMPLETE]", e_cut ? "  [CUT]" : "" );
  return e_eof ? 0 : e_marker;
}

// the scan, written (jwrite.inc's enc_scan() for a JPEG-LS frame); the
// writer's first pass has nothing to decide
template<class H> uint enc_scan_ls( H& h ) {
  uint n, v;
  if( h.ph==1 ) return 1;
  if( !jl_params() ) return 0;
  w_acc = 0; w_nbits = 0; w_err = 0; w_eobrun = 0; w_nbe = 0;
  jl_ff = 0; jl_bad = 0;
  if( !jl_scan<0>( h ) || w_err ) return 0;
  if( !w_cut ) {
    n = w_nbits ? (jl_ff ? 7u : 8u) - w_nbits : 0;
    v = h.pad( n );
    jw_put( h, v, int(n) );
  } else w_nbits = 0;   // (a cut scan: the rest of its bits the tail's)
  h.tail();
  return !w_err;
}
