//=============================================================================
// What a scan's data says, for a frontend that wants to know (jpgfp).
//
// entropy.inc only walks the data.  With PJPG_COEFS defined it also hands every
// value it decodes to this file, which keeps two things:
//
//  * cf_h, a hash of all the coefficients.  It is a sum over them, each times a
//    constant that depends on where it is.  A progressive scan adds bits to a
//    coefficient, so that is what it does to the sum too: the hash comes out the
//    same however the coefficients were split into scans, coded, or restarted,
//    and none of them has to be kept for it.
//  * cf_lo[], of each block the cf_r x cf_r lowest coefficients, which is as much
//    as a small version of the image takes.  cf_r is 1 for a big image.
//
// A lossless frame has samples instead, and all of them are kept, in cf_pl[],
// since its predictions need them.
//
// Blocks outside of the image, which only an interleaved scan has, count for
// nothing.
//
// It is of the first frame that has a scan, and cf_f says what that was like:
// whatever comes later in a damaged file, the buffers are of that size.
//=============================================================================

qword cf_h;
struct cf_frame {
  jpeg_component_info ci[256];
  uint n, w, h, nc;        // its number, size and number of components
  uint maxh, maxv;
  int  prec, ll;
};

cf_frame cf_f;
uint  cf_on;               // the buffers are there, for cf_f
uint  cf_fail;             // or they could not be had
uint  cf_skip;             // this scan is not for them
uint  cf_nc;               // components kept, at most 4
uint  cf_r;
int*  cf_lo[4];            // blocks_total * cf_r*cf_r, not dequantised
word* cf_pl[4];
uint  cf_pw[4], cf_ph[4];  // cf_pl's size: whole MCUs
qword* cf_sg[4];           // progressive: bit k set if coefficient k is negative
word  cf_q[4][64];         // the tables the components were coded with
uint  cf_q_ok[4];
qword cf_qh;               // the hash of all components' tables

int   cf_v;                // what the last code said
uint  cf_live;             // there is data, rather than the padding past its end
uint  cf_row0;             // lossless: the MCU row the restart interval began in
uint  cf_mx, cf_my;        // the MCU
uint  cf_bx[10], cf_by[10];// where in the MCU its blocks are
int*  cf_p;                // the current block's part of cf_lo, 0 for none
qword cf_a;                // and its part of the constants, 0 for none
qword* cf_s;
qword cf_b[64];            // a coefficient's part
byte  cf_ix[64];           // and place in cf_p, or 255

static qword cf_mix( qword x ) {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x^(x>>30))*0xBF58476D1CE4E5B9ULL;
  x = (x^(x>>27))*0x94D049BB133111EBULL;
  return x^(x>>31);
}

static qword cf_place( uint c, uint x, uint y ) { return cf_mix( (qword(c+1)<<56) + (qword(y)<<28) + x ); }

void cf_reset( void ) {
  uint c;
  for( c=0; c<4; c++ ) {
    free( cf_lo[c] ); cf_lo[c] = 0;
    free( cf_pl[c] ); cf_pl[c] = 0;
    free( cf_sg[c] ); cf_sg[c] = 0;
    cf_q_ok[c] = 0;
  }
  cf_on = 0; cf_fail = 0; cf_h = 0; cf_qh = 0; cf_nc = 0; cf_r = 0;
}

// The buffers for this frame.  A small image is kept at 1/1, a bigger one at the
// scale where its short side still has over 128 pixels, down to 1/8.
void cf_alloc( void ) {
  uint c,k,m,z;
  cf_reset();
  memcpy( cf_f.ci, comp_info, sizeof(cf_f.ci) );
  cf_f.n    = n_frame;
  cf_f.w    = image_width;          cf_f.h    = image_height;
  cf_f.maxh = max_h_samp_factor;    cf_f.maxv = max_v_samp_factor;
  cf_f.prec = data_precision;       cf_f.ll   = sof_lossless!=0;
  cf_f.nc   = uint(num_components);
  cf_nc = cf_f.nc<4 ? cf_f.nc : 4;
  m = cf_f.w<cf_f.h ? cf_f.w : cf_f.h;
  cf_r = m<=256 ? 8 : m<=512 ? 4 : m<=1024 ? 2 : 1;
  for( k=0; k<64; k++ ) {
    cf_b[k] = cf_mix( 0x636F6566u+k ) | 1;
    z = jpeg_natural_order[k];
    cf_ix[k] = ((z&7)<cf_r) && ((z>>3)<cf_r) ? byte( (z>>3)*cf_r + (z&7) ) : byte(255);
  }
  for( c=0; c<cf_nc; c++ ) {
    jpeg_component_info& ci = comp_info[c];
    if( sof_lossless ) {
      cf_pw[c] = uint(jround_up( int(ci.width_in_blocks),  ci.h_samp_factor ));
      cf_ph[c] = uint(jround_up( int(ci.height_in_blocks), ci.v_samp_factor ));
      cf_pl[c] = (word*)calloc( size_t(cf_pw[c])*cf_ph[c], sizeof(word) );
      if( cf_pl[c]==0 ) cf_fail = 1;
      continue;
    }
    cf_lo[c] = (int*)calloc( size_t(ci.blocks_total)*cf_r*cf_r, sizeof(int) );
    if( cf_lo[c]==0 ) cf_fail = 1;
    if( progressive_mode ) {
      cf_sg[c] = (qword*)calloc( ci.blocks_total, 8 );
      if( cf_sg[c]==0 ) cf_fail = 1;
    }
  }
  cf_on = 1;
}

// At the start of a scan, once its geometry is known.
void cf_scan( void ) {
  uint i,j,k,c,n;
  if( !cf_on ) cf_alloc();
  cf_skip = cf_fail || (cf_f.n!=n_frame);
  if( cf_skip ) return;
  for( i=0,n=0; i<uint(comps_in_scan); i++ ) {
    jpeg_component_info& ci = *cur_comp_info[i];
    for( j=0; (j<uint(ci.MCU_blocks)) && (n<10); j++,n++ ) {
      cf_bx[n] = j % uint(ci.MCU_width);
      cf_by[n] = j / uint(ci.MCU_width);
    }
    // libjpeg's rule: a component's table is the one there is at its first scan.
    c = cs_cmp[i];
    if( (c>=4) || cf_q_ok[c] || sof_lossless ) continue;
    cf_q_ok[c] = 1;
    memcpy( cf_q[c], quant_tbl[ci.quant_tbl_no&3].quantval, sizeof(cf_q[c]) );
    for( k=0; k<64; k++ ) cf_qh += cf_place( c, k, 0 )*cf_q[c][k];
  }
  cf_row0 = 0;
}

void cf_mcu( uint row, uint col ) { cf_my = row; cf_mx = col; cf_live = !e_short && !cf_skip; }

// Block blkn of the MCU is next.
void cf_block( uint blkn ) {
  uint i = uint(MCU_membership[blkn]), c = cs_cmp[i], x,y,b;
  jpeg_component_info& ci = cf_f.ci[c];
  cf_p = 0; cf_a = 0; cf_s = 0;
  x = cf_mx*uint(cur_comp_info[i]->MCU_width)  + cf_bx[blkn];
  y = cf_my*uint(cur_comp_info[i]->MCU_height) + cf_by[blkn];
  if( !cf_live || cf_f.ll || (x>=ci.width_in_blocks) || (y>=ci.height_in_blocks) ) return;
  cf_a = cf_place( c, x, y );
  if( c>=cf_nc ) return;
  b = y*ci.width_in_blocks + x;
  cf_p = cf_lo[c] + size_t(b)*cf_r*cf_r;
  if( cf_sg[c] ) cf_s = cf_sg[c] + b;
}

// Coefficient k (in zigzag order) of the current block is v more than it was.
void cf_add( int k, int v ) {
  if( uint(k)>63 ) return;                         // damage, and noted as such
  cf_h += cf_a*cf_b[k]*qword(sqword(v));
  if( cf_p && (cf_ix[k]!=255) ) cf_p[cf_ix[k]] += v;
}

// An AC coefficient's first bits, and one more of one that has some already.
void cf_new( int k, int v ) {
  if( cf_s && (v<0) && (uint(k)<64) ) *cf_s |= qword(1)<<k;
  cf_add( k, v );
}
void cf_more( int k ) {
  int v = 1<<Al;
  cf_add( k, (cf_s && ((*cf_s>>k)&1)) ? -v : v );
}

// ---- lossless -----------------------------------------------------------------

// The difference of the sample that is block blkn of the MCU (T.81 H.1.2).
// Samples are kept as they come out, with the point transform undone.
void cf_diff( uint blkn, int d ) {
  uint i = uint(MCU_membership[blkn]), c = cs_cmp[i], x,y,w;
  int  a,b,e,p;
  word* q;
  if( !cf_live || !cf_f.ll || (c>=cf_nc) ) return;
  x = cf_mx*uint(cur_comp_info[i]->MCU_width)  + cf_bx[blkn];
  y = cf_my*uint(cur_comp_info[i]->MCU_height) + cf_by[blkn];
  w = cf_pw[c];
  if( (x>=w) || (y>=cf_ph[c]) ) return;
  q = cf_pl[c] + size_t(y)*w + x;
  if( y==cf_row0*uint(cur_comp_info[i]->MCU_height) ) p = x ? q[-1]>>Al : 1<<(data_precision-Al-1);
  else if( x==0 ) p = q[-int(w)]>>Al;
  else {
    a = q[-1]>>Al; b = q[-int(w)]>>Al; e = q[-int(w)-1]>>Al;
    switch( Ss ) {
    case 1:  p = a; break;
    case 2:  p = b; break;
    case 3:  p = e; break;
    case 4:  p = a+b-e; break;
    case 5:  p = a+((b-e)>>1); break;
    case 6:  p = b+((a-e)>>1); break;
    default: p = (a+b)>>1; break;
    }
  }
  *q = word( (p+d)<<Al );
}

// A line of a JPEG-LS scan's component i.
void cf_line( uint i, uint y, const int* p, uint n ) {
  uint x,c = cs_cmp[i];
  word* q;
  if( cf_skip || !cf_f.ll || (c>=cf_nc) || (n>cf_pw[c]) || (y>=cf_ph[c]) ) return;
  q = cf_pl[c] + size_t(y)*cf_pw[c];
  for( x=0; x<n; x++ ) q[x] = word(p[x]);
}

// ---- the result ---------------------------------------------------------------

// The hash of everything that makes the pixels: the coefficients or samples, the
// quantisation, the size, and how the components are sampled.
qword cf_hash( void ) {
  uint  c,x,y;
  qword h = cf_h;
  if( cf_f.ll ) {
    for( c=0; c<cf_nc; c++ ) if( cf_pl[c] )
      for( y=0; y<cf_f.ci[c].height_in_blocks; y++ )
        for( x=0; x<cf_f.ci[c].width_in_blocks; x++ ) h += cf_place( c, x, y )*cf_pl[c][ size_t(y)*cf_pw[c] + x ];
  }
  h = cf_mix( h ^ cf_mix( cf_qh ) );
  h = cf_mix( h ^ ((qword(cf_f.w)<<32) + cf_f.h) );
  h = cf_mix( h ^ ((qword(cf_f.nc)<<32) + (uint(cf_f.prec)<<1) + (cf_f.ll)) );
  for( c=0; c<cf_f.nc; c++ )
    h = cf_mix( h ^ ((qword(cf_f.ci[c].width_in_blocks)<<32) + cf_f.ci[c].height_in_blocks) );
  return h;
}
