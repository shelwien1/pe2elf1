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
//    There are 8 of it, for the image turned in all ways, as jpegtran would do
//    it.  See cf_turn below.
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

// A way to turn an image is 3 bits: transpose it if 4 is set, then mirror it left
// to right if 1 is, and top to bottom if 2 is.  To the DCT mirroring is a change
// of sign of the odd frequencies in that direction.
enum { cf_turns = 8 };

qword cf_h[cf_turns];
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
qword cf_qh[2];            // the hash of all components' tables, and transposed

int   cf_v;                // what the last code said
uint  cf_live;             // there is data, rather than the padding past its end
uint  cf_row0;             // lossless: the MCU row the restart interval began in
uint  cf_mx, cf_my;        // the MCU
uint  cf_bx[10], cf_by[10];// where in the MCU its blocks are
int*  cf_p;                // the current block's part of cf_lo, 0 for none
qword* cf_s;
uint  cf_in;               // it is inside of the image: 1, and 2 with something in it
uint  cf_c, cf_x, cf_y;    // which one it is
qword cf_t[2][4];          // its sums, as it is and transposed, by which of its
                           // frequencies are odd: 1 for the horizontal one, 2
qword cf_b[2][64];         // a coefficient's constant in them
byte  cf_odd[2][64];       // which of the 4 sums it is in
byte  cf_ix[64];           // and place in cf_p, or 255

static qword cf_mix( qword x ) {
  x += 0x9E3779B97F4A7C15ULL;
  x = (x^(x>>30))*0xBF58476D1CE4E5B9ULL;
  x = (x^(x>>27))*0x94D049BB133111EBULL;
  return x^(x>>31);
}

// The constant of a place, which is the product of one for each coordinate.
static qword cf_at( uint c, uint f_y, uint x ) { return cf_mix( (qword(c+1)<<40) + (qword(f_y)<<32) + x ); }

void cf_reset( void ) {
  uint c;
  for( c=0; c<4; c++ ) {
    free( cf_lo[c] ); cf_lo[c] = 0;
    free( cf_pl[c] ); cf_pl[c] = 0;
    free( cf_sg[c] ); cf_sg[c] = 0;
    cf_q_ok[c] = 0;
  }
  bzero( cf_h ); bzero( cf_qh ); bzero( cf_t[0] ); bzero( cf_t[1] );
  cf_on = 0; cf_fail = 0; cf_nc = 0; cf_r = 0; cf_in = 0;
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
    z = jpeg_natural_order[k];
    cf_b[0][k] = cf_mix( 0x636F6566u+z ) | 1;
    cf_b[1][k] = cf_mix( 0x636F6566u+(z&7)*8+(z>>3) ) | 1;
    cf_odd[0][k] = byte( (z&1) + (z>>3&1)*2 );
    cf_odd[1][k] = byte( (z&1)*2 + (z>>3&1) );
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
    // libjpeg's rule: a component's table is the one there is at its first scan.  If
    // there is none, zeroes: what is in it still is of another image.
    c = cs_cmp[i];
    if( (c>=4) || cf_q_ok[c] || sof_lossless ) continue;
    cf_q_ok[c] = 1;
    const JQUANT_TBL& q = quant_tbl[ci.quant_tbl_no&3];
    if( q.f_undef ) bzero( cf_q[c] ); else memcpy( cf_q[c], q.quantval, sizeof(cf_q[c]) );
    for( k=0; k<64; k++ ) {
      cf_qh[0] += cf_at( c, 2, k )*cf_q[c][k];
      cf_qh[1] += cf_at( c, 2, (k&7)*8+(k>>3) )*cf_q[c][k];
    }
  }
  cf_row0 = 0;
}

void cf_mcu( uint row, uint col ) { cf_my = row; cf_mx = col; cf_live = !e_short && !cf_skip; }

// The current block is done: add it to the 8 hashes.
void cf_flush( void ) {
  uint  g,i,t,x,y,w,h;
  qword a,s;
  if( cf_in==2 ) for( g=0; g<cf_turns; g++ ) {
    t = g>>2;
    x = t ? cf_y : cf_x; w = t ? cf_f.ci[cf_c].height_in_blocks : cf_f.ci[cf_c].width_in_blocks;
    y = t ? cf_x : cf_y; h = t ? cf_f.ci[cf_c].width_in_blocks : cf_f.ci[cf_c].height_in_blocks;
    a = cf_at( cf_c, 0, g&1 ? w-1-x : x )*cf_at( cf_c, 1, g&2 ? h-1-y : y );
    for( s=0,i=0; i<4; i++ ) { if( (0x6>>(i&g&3))&1 ) s -= cf_t[t][i]; else s += cf_t[t][i]; }
    cf_h[g] += a*s;
  }
  if( cf_in==2 ) { bzero( cf_t[0] ); bzero( cf_t[1] ); }
  cf_in = 0;
}

// Block blkn of the MCU is next.
void cf_block( uint blkn ) {
  uint i = uint(MCU_membership[blkn]), c = cs_cmp[i], x,y,b;
  jpeg_component_info& ci = cf_f.ci[c];
  cf_flush();
  cf_p = 0; cf_s = 0;
  x = cf_mx*uint(cur_comp_info[i]->MCU_width)  + cf_bx[blkn];
  y = cf_my*uint(cur_comp_info[i]->MCU_height) + cf_by[blkn];
  if( !cf_live || cf_f.ll || (x>=ci.width_in_blocks) || (y>=ci.height_in_blocks) ) return;
  cf_in = 1; cf_c = c; cf_x = x; cf_y = y;
  if( c>=cf_nc ) return;
  b = y*ci.width_in_blocks + x;
  cf_p = cf_lo[c] + size_t(b)*cf_r*cf_r;
  if( cf_sg[c] ) cf_s = cf_sg[c] + b;
}

// Coefficient k (in zigzag order) of the current block is v more than it was.
void cf_add( int k, int v ) {
  if( (uint(k)>63) || (cf_in==0) ) return;         // damage, and noted as such
  cf_t[0][cf_odd[0][k]] += cf_b[0][k]*qword(sqword(v));
  cf_t[1][cf_odd[1][k]] += cf_b[1][k]*qword(sqword(v));
  cf_in = 2;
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
  *q = word( uint(p+d)<<Al );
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
//
// Of the 8 for the image turned in all ways the smallest is taken, which is the
// same one for all of those.  turn is which it was, so that with this the same
// too it is the same without any turning.
qword cf_hash( uint& turn ) {
  uint  c,x,y,w,h,g,t;
  qword r,best = 0;
  cf_flush();
  if( cf_f.ll ) for( c=0; c<cf_nc; c++ ) if( cf_pl[c] ) {
    w = cf_f.ci[c].width_in_blocks; h = cf_f.ci[c].height_in_blocks;
    for( y=0; y<h; y++ ) {
      const word* p = cf_pl[c] + size_t(y)*cf_pw[c];
      qword s[2][2] = {{0,0},{0,0}};                // x as x and as y, and mirrored
      for( x=0; x<w; x++ ) for( t=0; t<2; t++ ) {
        s[t][0] += cf_at( c, t, x )*p[x];
        s[t][1] += cf_at( c, t, w-1-x )*p[x];
      }
      for( g=0; g<4; g++ ) {
        cf_h[g]   += s[0][g&1] *cf_at( c, 1, g&2 ? h-1-y : y );
        cf_h[4+g] += s[1][g>>1]*cf_at( c, 0, g&1 ? h-1-y : y );
      }
    }
  }
  for( g=0; g<cf_turns; g++ ) {
    #define WH(a,b) ( (qword(t ? b : a)<<32) + (t ? a : b) )
    t = g>>2;
    r = cf_mix( cf_h[g] ^ cf_mix( cf_qh[t] ) );
    r = cf_mix( r ^ WH( cf_f.w, cf_f.h ) );
    r = cf_mix( r ^ ((qword(cf_f.nc)<<32) + (uint(cf_f.prec)<<1) + cf_f.ll) );
    for( c=0; c<cf_f.nc; c++ ) r = cf_mix( r ^ WH( cf_f.ci[c].width_in_blocks, cf_f.ci[c].height_in_blocks ) );
    if( (g==0) || (r<best) ) { best = r; turn = g; }
    #undef WH
  }
  return best;
}
