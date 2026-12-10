//=============================================================================
// (pjpg) The scan writer: the entropy-coded bytes of the scan whose SOS was
// parsed last, from the coefficient planes (cpl), by libjpeg's encoder rules
// (jchuff.c, jcphuff.c): byte stuffing, a restart marker every
// restart_interval MCUs numbered modulo 8, end-of-band runs ended at 0x7FFF,
// before a restart marker and when the correction bits would overflow
// libjpeg's buffer. A port of komla-jpeg's m_encode_scan, m_encode_seq,
// m_encode_dc, m_encode_ac_first, m_encode_ac_refine, m_emit_eobrun and
// m_end_of_band.
//
// What the coefficients do not determine comes from the host, in the order
// the capture logged it (entropy.inc):
//
//   h.put(b)               a byte of the scan
//   h.pad(n)               the n (0..7) padding bits of a byte alignment
//   h.eob_end(forced, r)   at a block that ends its band: whether the
//                          end-of-band run ends there. forced >= 0 where the
//                          encoder had no choice (that is the answer), -1
//                          where it had; r is what libjpeg would do
//   h.tail()               the bytes after the scan's last flush
//
// Included in struct pjpg (from entropy.inc); a plain call, on the caller's
// stack, while the parser coroutine is suspended. Needs scan_ready set (the
// parser's f_entropy 2 path) and the planes. Returns 1, or 0 when the
// coefficients cannot be written (a symbol missing from a table, a value or
// a run out of range): the bytes written so far are then meaningless.
//=============================================================================

uint  scan_ready;          // the last SOS's scan can be written (f_entropy 2)
qword w_acc;
uint  w_nbits;
uint  w_err;
uint  w_eobrun;
uint  w_nbe;               // correction bits buffered with the run
byte  w_be[1024];
byte  w_br[64];

static uint w_bitlen( uint a ) { uint n = 0; while( a ) { n++; a >>= 1; } return n; }

template<class H> void w_put( H& h, uint v, uint n ) {
  if( n==0 ) return;
  w_acc = (w_acc<<n) | (qword(v) & ((qword(1)<<n)-1));
  w_nbits += n;
  while( w_nbits>=8 ) {
    byte b = byte( w_acc >> (w_nbits-8) );
    h.put( b );
    if( b==0xFF ) h.put( 0 );
    w_nbits -= 8;
  }
}
// (pjpg) w_fq: where the symbols are counted, [class][table][symbol] (class
// 0 DC, 1 AC), or null; w_cnt_only: counted and not written (the tables may
// be placeholders: the bits then mean nothing)
uint* w_fq;
uint  w_cnt_only;
template<class H> void w_sym( H& h, uint isDC, uint tbl, uint s ) {
  if( (s>=256) || (tbl>=4) ) { w_err = 1; return; }
  if( w_fq ) w_fq[ ((isDC?0:1)*4 + tbl)*256 + s ]++;
  if( w_cnt_only ) return;
  if( e_len[isDC?0:1][tbl][s]==0 ) { w_err = 1; return; }
  w_put( h, e_code[isDC?0:1][tbl][s], e_len[isDC?0:1][tbl][s] );
}
uint w_pad_len( void ) { return (8 - (w_nbits & 7)) & 7; }

uint w_actbl( void ) { return uint( comp_info[cs_cmp[0]].ac_tbl_no ) & 3; }

template<class H> void w_emit_eobrun( H& h ) {
  uint n,i;
  if( w_eobrun>0 ) {
    n = w_bitlen(w_eobrun) - 1;
    if( n>14 ) { w_err = 1; return; }
    w_sym( h, 0, w_actbl(), n<<4 );
    w_put( h, w_eobrun, n );
    w_eobrun = 0;
    for( i=0; i<w_nbe; i++ ) w_put( h, w_be[i], 1 );
    w_nbe = 0;
  }
}

template<class H> void w_dc( H& h, uint tbl, int v, int& pred ) {
  int d = v - pred;
  uint a,n;
  pred = v;
  a = uint( d<0 ? -d : d );
  n = w_bitlen(a);
  if( n>15 ) { w_err = 1; return; }
  w_sym( h, 1, tbl, n );
  w_put( h, d<0 ? uint(d-1) : uint(d), n );
}

template<class H> void w_seq( H& h, const short* b, uint c, int& pred ) {
  uint k,r,n,at;
  int v;
  w_dc( h, uint(comp_info[c].dc_tbl_no)&3, b[0], pred );
  at = uint(comp_info[c].ac_tbl_no) & 3;
  r = 0;
  for( k=1; k<64; k++ ) {
    v = b[ jpeg_natural_order[k] ];
    if( v==0 ) { r++; continue; }
    while( r>15 ) { w_sym( h, 0, at, 0xF0 ); r -= 16; }
    n = w_bitlen( uint(v<0 ? -v : v) );
    if( n>15 ) { w_err = 1; return; }
    w_sym( h, 0, at, (r<<4)+n );
    w_put( h, v<0 ? uint(v-1) : uint(v), n );
    r = 0;
  }
  if( r>0 ) w_sym( h, 0, at, 0 );
}

template<class H> void w_end_of_band( H& h, uint free, uint libjpeg ) {
  uint forced = (w_eobrun==0x7FFF);
  uint flush = h.eob_end( (forced || !free) ? int(forced) : -1, libjpeg );
  if( flush ) w_emit_eobrun( h );
}

template<class H> void w_ac_first( H& h, const short* b, uint free ) {
  uint k,r,n,a,at;
  int v;
  at = w_actbl();
  r = 0;
  for( k=uint(Ss); k<=uint(Se); k++ ) {
    v = b[ jpeg_natural_order[k] ];
    a = uint( v<0 ? -v : v ) >> Al;
    if( a==0 ) { r++; continue; }
    w_emit_eobrun( h );
    while( r>15 ) { w_sym( h, 0, at, 0xF0 ); r -= 16; }
    n = w_bitlen(a);
    if( n>15 ) { w_err = 1; return; }
    w_sym( h, 0, at, (r<<4)+n );
    w_put( h, v<0 ? ~a : a, n );
    r = 0;
  }
  if( r>0 ) {
    w_eobrun++;
    w_end_of_band( h, free, 0 );
  }
}

template<class H> void w_ac_refine( H& h, const short* b, uint free ) {
  uint k,r,a,at,eob,nbr,i;
  uint ab[64];
  int v;
  at = w_actbl();
  eob = 0;
  for( k=uint(Ss); k<=uint(Se); k++ ) {
    v = b[ jpeg_natural_order[k] ];
    ab[k] = uint( v<0 ? -v : v ) >> Al;
    if( ab[k]==1 ) eob = k;
  }
  r = 0; nbr = 0;
  for( k=uint(Ss); k<=uint(Se); k++ ) {
    a = ab[k];
    if( a==0 ) { r++; continue; }
    while( (r>15) && (k<=eob) ) {
      w_emit_eobrun( h );
      w_sym( h, 0, at, 0xF0 );
      r -= 16;
      for( i=0; i<nbr; i++ ) w_put( h, w_br[i], 1 );
      nbr = 0;
    }
    if( a>1 ) { w_br[nbr++] = byte(a&1); continue; }
    w_emit_eobrun( h );
    w_sym( h, 0, at, (r<<4)+1 );
    w_put( h, b[ jpeg_natural_order[k] ]>=0, 1 );
    for( i=0; i<nbr; i++ ) w_put( h, w_br[i], 1 );
    nbr = 0;
    r = 0;
  }
  if( (r>0) || (nbr>0) ) {
    w_eobrun++;
    if( w_nbe+nbr > sizeof(w_be) ) { w_err = 1; return; }
    for( i=0; i<nbr; i++ ) w_be[w_nbe++] = w_br[i];
    w_end_of_band( h, free, w_nbe>937 );
  }
}

// whether block m of a progressive AC scan emits no symbol of its own (it
// can only extend a run)
uint w_pure( uint m ) {
  uint c = cs_cmp[0], row = m / MCUs_per_row, col = m % MCUs_per_row, k, a;
  const short* b;
  int v;
  if( (col>=cpw[c]) || (row>=cph[c]) ) return 1;
  b = cpl[c] + (size_t(row)*cpw[c]+col)*64;
  for( k=uint(Ss); k<=uint(Se); k++ ) {
    v = b[ jpeg_natural_order[k] ];
    a = uint( v<0 ? -v : v ) >> Al;
    if( Ah==0 ? (a!=0) : (a==1) ) return 0;
  }
  return 1;
}

template<class H> uint enc_scan( H& h ) {
  uint m,mcus,ri,rst,blkn,c,ci,n,v,iend,free,acs;
  int pred[4] = {0,0,0,0};
  if( !scan_ready ) return 0;
  if( !cap_scan_begin() ) return 0;
  w_acc = 0; w_nbits = 0; w_err = 0; w_eobrun = 0; w_nbe = 0;
  mcus = MCUs_per_row * MCU_rows_in_scan;
  ri = restart_interval;
  rst = 0;
  acs = progressive_mode && (Ss>0);
  for( m=0; m<mcus; m++ ) {
    if( ri && m && (m%ri==0) ) {
      w_emit_eobrun( h );
      n = w_pad_len();
      v = h.pad( n );
      w_put( h, v, n );
      h.put( 0xFF );
      h.put( byte(0xD0 + (rst&7)) );
      rst++;
      pred[0] = pred[1] = pred[2] = pred[3] = 0;
    }
    cap_mcu_at( m / MCUs_per_row, m % MCUs_per_row );
    free = 0;
    if( acs ) {
      iend = ri ? (m/ri+1)*ri : mcus;
      if( iend>mcus ) iend = mcus;
      free = (m+1<iend) && w_pure(m+1);
    }
    for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
      ci = uint(MCU_membership[blkn]);
      c = cap_c[blkn];
      const short* b = cblk[blkn];
      if( !progressive_mode ) w_seq( h, b, c, pred[ci] );
      else if( Ss==0 ) {
        if( Ah==0 ) w_dc( h, uint(comp_info[c].dc_tbl_no)&3, b[0]>>Al, pred[ci] );
        else w_put( h, uint(b[0]>>Al) & 1, 1 );
      }
      else if( Ah==0 ) w_ac_first( h, b, free );
      else w_ac_refine( h, b, free );
    }
    if( w_err ) return 0;
  }
  w_emit_eobrun( h );
  n = w_pad_len();
  v = h.pad( n );
  w_put( h, v, n );
  h.tail();
  return !w_err;
}
