//=============================================================================
// (pjpg) The scan writer: the entropy-coded bytes of the scan whose SOS was
// parsed last, from the coefficient planes (cpl), by libjpeg's encoder rules
// (jchuff.c, jcphuff.c): byte stuffing, a restart marker every
// restart_interval MCUs numbered modulo 8, end-of-band runs ended at 0x7FFF,
// before a restart marker and when the correction bits would overflow
// libjpeg's buffer. A port of komla-jpeg's m_encode_scan, m_encode_seq,
// m_encode_dc, m_encode_ac_first, m_encode_ac_refine, m_emit_eobrun and
// m_end_of_band. An arithmetic-coded scan: jcarith.c's encoder (below,
// enc_scan_ar).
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
//   h.gap(g)               (version 22) a gap's bytes (entropy.inc's
//                          pj_gap): its MCUs are not written, nor what the
//                          encoder holds back at its start (the bits of a
//                          byte not yet whole, an end-of-band run and its
//                          correction bits, the arithmetic coder's
//                          register and the bytes it stacks)
//   h.rst()                (version 27) the fill bytes (FF) before a
//                          restart marker
//   h.at_mcu(m)            the MCU about to be written (a restart marker
//                          before it belongs to the MCU before)
//
// Included in struct pjpg (from entropy.inc); a plain call, on the caller's
// stack, while the parser coroutine is suspended. Needs scan_ready set (the
// parser's f_entropy 2 path) and the planes. Returns 1, or 0 when the
// coefficients cannot be written (a symbol missing from a table, a value or
// a run out of range): the bytes written so far are then meaningless.
//=============================================================================

uint  scan_ready;          // the last SOS's scan can be written (f_entropy 2)
uint  w_zm;                // (version 81) a sequential scan's blocks end their zeros:
                           // 0 an EOB, 1 a ZRL each 16 and an EOB for any left, 2 a ZRL
                           // each 16 another follows and an EOB (entropy.inc's zr_fits())
uint  w_cut;               // a cut scan (entropy.inc's f_cut): 1 + the MCUs
                           // written, ending without padding, its last
                           // byte's bits the tail's; 0 the whole scan
const pj_gap* w_gp;        // the scan's gaps (version 22), in order, and
uint  w_ngp;               // how many (the caller's to set)
qword w_acc;
uint  w_nbits;
uint  w_dry;               // the bits not wanted (the host's pass 1): w_nbits mod 8 alone
uint  w_err;
uint  w_eobrun;
uint  w_nbe;               // correction bits buffered with the run
byte  w_be[1024];
// (pjpg) the run of end-of-bands at an MCU's start, its correction bits, and
// the end-of-band decisions taken before it (wp_chunk())
struct wp_cap { uint eobrun, nbe, ei; byte be[1024]; };

static uint w_bitlen( uint a ) { return a ? 32 - uint(__builtin_clz(a)) : 0; }

template<class H> void w_put( H& h, uint v, uint n ) {
  if( n==0 ) return;
  if( w_dry ) { w_nbits = (w_nbits+n) & 7; return; }
  w_acc = (w_acc<<n) | (qword(v) & ((qword(1)<<n)-1));
  w_nbits += n;
  while( w_nbits>=8 ) {
    byte b = byte( w_acc >> (w_nbits-8) );
    h.put( b );
    if( b==0xFF ) h.put( 0 );
    w_nbits -= 8;
  }
}
// n bits of v (to 64), the first v's most significant
template<class H> void w_putn( H& h, qword v, uint n ) {
  if( n>32 ) { w_put( h, uint(v>>32), n-32 ); n = 32; }
  w_put( h, uint(v), n );
}
// a block's coefficients as bits, z those whose magnitude >> al is not 0, o
// those where it is 1: with AVX2 all 64, by natural index (w_zz() puts them
// in zigzag order); without, those in zigzag order k from s0 to s1, by k
static INLINE void w_nat( const short* b, uint s0, uint s1, uint al, qword& z, qword& o ) {
#ifdef PJPG_AVX2
  // (unsigned 16-bit, abs(-32768) 32768)
  (void)s0, (void)s1;
  const __m256i c1 = _mm256_set1_epi16( 1 );
  const __m128i sh = _mm_cvtsi32_si128( int(al) );
  __m256i e[4], f[4];
  for( int i=0; i<4; i++ ) {
    const __m256i a = _mm256_srl_epi16( _mm256_abs_epi16( _mm256_loadu_si256( (const __m256i*)(b + 16*i) ) ), sh );
    e[i] = _mm256_cmpeq_epi16( a, _mm256_setzero_si256() );
    f[i] = _mm256_cmpeq_epi16( a, c1 );
  }
  auto bits = [&]( const __m256i* x ) {
    return qword( uint( _mm256_movemask_epi8( _mm256_permute4x64_epi64( _mm256_packs_epi16( x[0], x[1] ), 0xD8 ) ) ) )
      | qword( uint( _mm256_movemask_epi8( _mm256_permute4x64_epi64( _mm256_packs_epi16( x[2], x[3] ), 0xD8 ) ) ) ) << 32;
  };
  z = ~bits( e ), o = bits( f );
#else
  z = 0, o = 0;
  for( uint k=s0; k<=s1; k++ ) {
    const int v = b[ jpeg_natural_order[k] ];
    const uint a = uint( v<0 ? -v : v ) >> al;
    z |= qword(a!=0) << k;
    o |= qword(a==1) << k;
  }
#endif
}
// w_nat()'s bits by zigzag index, of s0 to s1
static INLINE void w_zz( qword z, qword o, uint s0, uint s1, qword& nz, qword& one ) {
#ifdef PJPG_AVX2
  const qword band = (~qword(0) >> (63-s1)) & (~qword(0) << s0);
  qword zz = 0, oz = 0;
  for( uint j=0; j<8; j++ ) zz |= pj_zz.t[j][ byte(z >> 8*j) ], oz |= pj_zz.t[j][ byte(o >> 8*j) ];
  nz = zz & band, one = oz & band;
#else
  (void)s0, (void)s1;
  nz = z, one = o;
#endif
}
// a block's coefficients in zigzag order k from s0 to s1 as bits: nz those
// whose magnitude >> al is not 0, one those where it is 1
static INLINE void w_masks( const short* b, uint s0, uint s1, uint al, qword& nz, qword& one ) {
  qword z, o;
  w_nat( b, s0, s1, al, z, o );
  w_zz( z, o, s0, s1, nz, one );
}
// (pjpg) w_masks()'s nz alone, with al 0 (the capture's refinement scans)
static INLINE qword w_nzz( const short* b, uint s0, uint s1 ) {
#ifdef PJPG_AVX2
  __m256i e[4];
  for( int i=0; i<4; i++ ) e[i] = _mm256_cmpeq_epi16( _mm256_loadu_si256( (const __m256i*)(b + 16*i) ), _mm256_setzero_si256() );
  const qword z = ~( qword( uint( _mm256_movemask_epi8( _mm256_permute4x64_epi64( _mm256_packs_epi16( e[0], e[1] ), 0xD8 ) ) ) )
    | qword( uint( _mm256_movemask_epi8( _mm256_permute4x64_epi64( _mm256_packs_epi16( e[2], e[3] ), 0xD8 ) ) ) ) << 32 );
  if( !(z & ~qword(1)) && s0 ) return 0;   // (none but the DC)
  qword zz = 0;
  for( uint j=0; j<8; j++ ) zz |= pj_zz.t[j][ byte(z >> 8*j) ];
  return zz & (~qword(0) >> (63-s1)) & (~qword(0) << s0);
#else
  qword zz = 0;
  for( uint k=s0; k<=s1; k++ ) zz |= qword( b[ jpeg_natural_order[k] ]!=0 ) << k;
  return zz;
#endif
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
// a symbol and n bits of v after it, in one w_put()
template<class H> INLINE void w_symv( H& h, uint isDC, uint tbl, uint s, uint v, uint n ) {
  if( (s>=256) || (tbl>=4) ) { w_err = 1; w_put( h, v, n ); return; }
  if( w_fq ) w_fq[ ((isDC?0:1)*4 + tbl)*256 + s ]++;
  const uint l = e_len[isDC?0:1][tbl][s];
  if( w_cnt_only || (l==0) ) { if( !w_cnt_only ) w_err = 1; w_put( h, v, n ); return; }
  w_put( h, (uint(e_code[isDC?0:1][tbl][s]) << n) | (v & ((1u<<n)-1)), l+n );
}
uint w_pad_len( void ) { return (8 - (w_nbits & 7)) & 7; }

uint w_actbl( void ) const { return uint( comp_info[cs_cmp[0]].ac_tbl_no ) & 3; }

template<class H> void w_emit_eobrun( H& h ) {
  uint n,i;
  if( w_eobrun>0 ) {
    n = w_bitlen(w_eobrun) - 1;
    if( n>14 ) { w_err = 1; return; }
    w_symv( h, 0, w_actbl(), n<<4, w_eobrun, n );
    w_eobrun = 0;
    for( i=0; i<w_nbe; ) {
      uint m = w_nbe-i < 24 ? w_nbe-i : 24, v = 0;
      for( uint j=0; j<m; j++ ) v = (v<<1) | w_be[i+j];
      w_put( h, v, m );
      i += m;
    }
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
  w_symv( h, 1, tbl, n, d<0 ? uint(d-1) : uint(d), n );
}

template<class H> void w_seq( H& h, const short* b, uint c, int& pred ) {
  uint k,r,n,at,prev;
  int v;
  qword nz, one;
  w_dc( h, uint(comp_info[c].dc_tbl_no)&3, b[0], pred );
  at = uint(comp_info[c].ac_tbl_no) & 3;
  w_masks( b, 1, 63, 0, nz, one );
  prev = 0;
  for( ; nz; nz &= nz-1 ) {
    k = uint(__builtin_ctzll(nz));
    r = k-prev-1, prev = k;
    v = b[ jpeg_natural_order[k] ];
    while( r>15 ) { w_sym( h, 0, at, 0xF0 ); r -= 16; }
    n = w_bitlen( uint(v<0 ? -v : v) );
    if( n>15 ) { w_err = 1; return; }
    w_symv( h, 0, at, (r<<4)+n, v<0 ? uint(v-1) : uint(v), n );
  }
  r = 63-prev;
  if( r>0 ) {
    if( w_zm ) { uint t = w_zm==1 ? r>>4 : (r-1)>>4; r -= 16*t; for( ; t; t-- ) w_sym( h, 0, at, 0xF0 ); }
    if( r>0 ) w_sym( h, 0, at, 0 );
  }
}

// (pjpg) the band Ss..Se as w_nat()'s bits
qword w_band_of( void ) const {
  qword b = 0;
  for( uint k=uint(Ss); k<=uint(Se) && k<64; k++ )
#ifdef PJPG_AVX2
    b |= qword(1) << (jpeg_natural_order[k] & 63);
#else
    b |= qword(1) << k;
#endif
  return b;
}

// (pjpg) MCUs m0 to m1 of a progressive AC scan (one component, a block an
// MCU, no gaps or cut) as enc_scan()'s first pass sees them, but for its
// runs of end-of-bands: each block's other symbols counted into fq (as
// w_fq), and how it ends into ev[m]: bit 0 a symbol of its own (the run
// before it emitted), 1 an end-of-band, 2 the next block (in the interval)
// has none of its own; refining, bits 3 on the correction bits it adds to
// the run, those bits (the first the most significant) in cb[m]. Reads the
// planes alone. 0 where enc_scan() would fail (w_err)
uint wp_ev( uint m0, uint m1, uint mend, uint ri, uint* fq, unsigned short* ev, qword* cb ) const {
  const uint R = MCUs_per_row, c = cap_c[0], at = w_actbl(), ss = uint(Ss), se = uint(Se), al = uint(Al), rf = Ah!=0;
  const qword band = w_band_of();
  uint* const q = fq + (4 + at)*256;
  qword cz = 0, co = 0, xz = 0, xo = 0;
  uint xm = ~0u;
  for( uint m=m0; m<m1; m++ ) {
    const uint row = m / R, col = m % R;
    const short* b = ( (col<cpw[c]) && (row<cph[c]) ) ? cpl[c] + (size_t(row)*cpw[c]+col)*64 : cap_junk;
    if( xm==m ) cz = xz, co = xo;
    else w_nat( b, ss, se, al, cz, co );
    xm = ~0u;
    uint free = 0, iend = ri ? (m/ri+1)*ri : mend;
    if( iend>mend ) iend = mend;
    if( m+1<iend ) {
      const uint r1 = (m+1) / R, c1 = (m+1) % R;
      if( (c1>=cpw[c]) || (r1>=cph[c]) ) free = 1;
      else {
        w_nat( cpl[c] + (size_t(r1)*cpw[c]+c1)*64, ss, se, al, xz, xo );
        xm = m+1;
        free = ( (rf ? xo : xz) & band )==0;
      }
    }
    qword nz, one;
    w_zz( cz, co, ss, se, nz, one );
    uint e = free << 2, prev = ss-1;
    if( !rf ) {   // (w_ac_first())
      if( nz ) e |= 1;
      for( ; nz; nz &= nz-1 ) {
        const uint k = uint(__builtin_ctzll(nz));
        uint r = k-prev-1;
        prev = k;
        const int v = b[ jpeg_natural_order[k] ];
        const uint av = uint( v<0 ? -v : v ) >> al;
        for( ; r>15; r -= 16 ) q[0xF0]++;
        const uint n = w_bitlen( av );
        if( n>15 ) return 0;
        q[(r<<4)+n]++;
      }
      if( se-prev>0 ) e |= 2;
    } else {      // (w_ac_refine())
      const uint last = one ? 63-uint(__builtin_clzll(one)) : 0;
      uint r = 0, nbr = 0;
      qword br = 0;
      if( one ) e |= 1;
      for( ; nz; nz &= nz-1 ) {
        const uint k = uint(__builtin_ctzll(nz));
        r += k-prev-1, prev = k;
        for( ; (r>15) && (k<=last); r -= 16 ) q[0xF0]++, br = 0, nbr = 0;
        if( !(one>>k & 1) ) {
          const int v = b[ jpeg_natural_order[k] ];
          const uint av = uint( v<0 ? -v : v ) >> al;
          br = (br<<1) | (av&1), nbr++;
          continue;
        }
        q[(r<<4)+1]++;
        br = 0, nbr = 0, r = 0;
      }
      r += se-prev;
      if( (r>0) || (nbr>0) ) e |= 2 | nbr << 3, cb[m] = br;
    }
    ev[m] = (unsigned short)e;
  }
  return 1;
}

// (pjpg) MCUs m0 to m1 of a progressive AC scan (one component, a block an
// MCU) with no gaps or cut, as enc_scan()'s second pass writes them, from
// the state its first pass had at m0 (cp: the run of end-of-bands, its
// correction bits, the decisions taken before it, of dl's dn): the bits
// unstuffed as ws_chunk()'s (o, ends, acc, nb), the run emitted at each
// interval's end and where m1 ends the scan or an interval; the run, its
// correction bits and the decisions taken at m1 into eo. Reads the planes,
// tables and decisions alone. 0 where enc_scan() would fail (w_err)
template<class B, class E> uint wp_chunk( uint m0, uint m1, uint mend, uint ri, const wp_cap& cp, const byte* dl, uint dn, B& o, E& ends, qword* acc, uint* nb, uint* eo ) const {
  const uint R = MCUs_per_row, c = cap_c[0], at = w_actbl(), ss = uint(Ss), se = uint(Se), al = uint(Al), rf = Ah!=0;
  const qword band = w_band;
  uint run = cp.eobrun, nbe = cp.nbe, ei = cp.ei, err = 0;
  byte be[sizeof(w_be)];
  if( nbe>sizeof(be) ) return 0;
  memcpy( be, cp.be, nbe );
  qword a = 0;
  uint n = 0;
  byte* p = o.data() + o.size();
  byte* pe = o.data() + o.cap;
  // l bits of v (l to 31)
  auto put = [&]( uint v, uint l ) {
    a = (a<<l) | (qword(v) & ((qword(1)<<l)-1)), n += l;
    while( n>=8 ) n -= 8, *p++ = byte( a >> n );
  };
  // l bits of v (l to 64), the first v's most significant
  auto putn = [&]( qword v, uint l ) {
    for( ; l>24; ) l -= 24, put( uint(v>>l), 24 );
    put( uint(v), l );
  };
  // AC symbol s and l bits of v after it
  auto sym = [&]( uint s, uint v, uint l ) {
    const uint sl = e_len[1][at][s];
    if( sl==0 ) { err = 1; return; }
    put( (uint(e_code[1][at][s]) << l) | (v & ((1u<<l)-1)), sl+l );
  };
  // (w_emit_eobrun())
  auto flush = [&]() {
    if( !run ) return;
    const uint e = w_bitlen( run ) - 1;
    if( e>14 ) { err = 1; return; }
    sym( e<<4, run, e );
    run = 0;
    for( uint i=0; i<nbe; ) {
      const uint k = nbe-i < 24 ? nbe-i : 24;
      uint v = 0;
      for( uint j=0; j<k; j++ ) v = (v<<1) | be[i+j];
      put( v, k );
      i += k;
    }
    nbe = 0;
  };
  // (w_end_of_band(), as the first pass decided)
  auto eob = [&]( uint free ) {
    uint f;
    if( run==0x7FFF ) f = 1;
    else if( !free ) f = 0;
    else if( ei<dn ) f = dl[ei++];
    else { err = 1; return; }
    if( f ) flush();
  };
  qword cz = 0, co = 0, xz = 0, xo = 0;
  uint xm = ~0u;
  for( uint m=m0; m<m1; m++ ) {
    if( size_t(pe-p) < 768 ) {   // (a block's bits and two runs', at most 5,500)
      const size_t u = size_t(p - o.data());
      o.n = u, o.room( u + 768 + (u>>1) );
      p = o.data() + u, pe = o.data() + o.cap;
    }
    if( ri && m>m0 && m%ri==0 ) {
      flush();
      ends.push_back( qword(p - o.data()) << 16 | (a & ((1u<<n)-1)) << 8 | n );
      a = 0, n = 0;
    }
    const uint row = m / R, col = m % R;
    const short* b = ( (col<cpw[c]) && (row<cph[c]) ) ? cpl[c] + (size_t(row)*cpw[c]+col)*64 : cap_junk;
    if( xm==m ) cz = xz, co = xo;
    else w_nat( b, ss, se, al, cz, co );
    xm = ~0u;
    // (free: whether the next block emits no symbol of its own)
    uint free = 0, iend = ri ? (m/ri+1)*ri : mend;
    if( iend>mend ) iend = mend;
    if( m+1<iend ) {
      const uint r1 = (m+1) / R, c1 = (m+1) % R;
      if( (c1>=cpw[c]) || (r1>=cph[c]) ) free = 1;
      else {
        w_nat( cpl[c] + (size_t(r1)*cpw[c]+c1)*64, ss, se, al, xz, xo );
        xm = m+1;
        free = ( (rf ? xo : xz) & band )==0;
      }
    }
    qword nz, one;
    w_zz( cz, co, ss, se, nz, one );
    uint prev = ss-1;
    if( !rf ) {   // (w_ac_first())
      for( ; nz; nz &= nz-1 ) {
        const uint k = uint(__builtin_ctzll(nz));
        uint r = k-prev-1;
        prev = k;
        const int v = b[ jpeg_natural_order[k] ];
        const uint av = uint( v<0 ? -v : v ) >> al;
        flush();
        for( ; r>15; r -= 16 ) sym( 0xF0, 0, 0 );
        const uint e = w_bitlen( av );
        if( e>15 ) return 0;
        sym( (r<<4)+e, v<0 ? ~av : av, e );
      }
      if( se-prev>0 ) run++, eob( free );
    } else {      // (w_ac_refine())
      const uint last = one ? 63-uint(__builtin_clzll(one)) : 0;
      uint r = 0, nbr = 0;
      qword br = 0;
      for( ; nz; nz &= nz-1 ) {
        const uint k = uint(__builtin_ctzll(nz));
        r += k-prev-1, prev = k;
        for( ; (r>15) && (k<=last); r -= 16 ) {
          flush();
          sym( 0xF0, 0, 0 );
          putn( br, nbr );
          br = 0; nbr = 0;
        }
        const int v = b[ jpeg_natural_order[k] ];
        if( !(one>>k & 1) ) {
          const uint av = uint( v<0 ? -v : v ) >> al;
          br = (br<<1) | (av&1), nbr++;
          continue;
        }
        flush();
        sym( (r<<4)+1, v>=0, 1 );
        putn( br, nbr );
        br = 0; nbr = 0;
        r = 0;
      }
      r += se-prev;
      if( (r>0) || (nbr>0) ) {
        run++;
        if( nbe+nbr > sizeof(be) ) return 0;
        for( uint i=0; i<nbr; i++ ) be[nbe++] = byte( br>>(nbr-1-i) & 1 );
        eob( free );
      }
    }
    if( err ) return 0;
  }
  if( (m1==mend) || (ri && (m1%ri==0)) ) flush();
  if( err ) return 0;
  o.n = size_t(p - o.data());
  *acc = a & ((qword(1)<<n)-1), *nb = n;
  eo[0] = run, eo[1] = nbe, eo[2] = ei;
  return 1;
}

// (pjpg) MCUs m0 to m1 of a sequential Huffman scan, or a progressive DC
// scan, with no gaps or cut, as enc_scan() writes them: the bits unstuffed (the caller stuffs them,
// PjCoro::ws_run()), their whole bytes appended to o, those past the last
// whole byte in *acc (*nb of them, below 8). With restart markers (ri) m0
// begins an interval, and each that ends before m1 ends in ends (its end in
// o, << 16, its last bits << 8 and their number, its padding the caller's);
// without, the DC predictions are those the blocks before m0 leave. The
// symbols counted into fq if not null ([class][table][symbol], as w_fq),
// and with cnt only counted. Reads the planes and tables alone (threads
// write a scan's ranges at once). 0 where enc_scan() would fail (w_err)
template<class B, class E> uint ws_chunk( uint m0, uint m1, uint ri, B& o, E& ends, qword* acc, uint* nb, uint* fq, uint cnt ) const {
  const uint R = MCUs_per_row, nbk = uint(blocks_in_MCU), one = comps_in_scan==1;
  uint ci[10], dt[10], at[10], hs[10], vs[10];
  const short* bp[10];
  int pred[4] = {0,0,0,0};
  if( nbk>10 ) return 0;
  for( uint k=0; k<nbk; k++ ) {
    const uint c = cap_c[k];
    ci[k] = uint(MCU_membership[k]) & 3;
    dt[k] = uint(comp_info[c].dc_tbl_no) & 3, at[k] = uint(comp_info[c].ac_tbl_no) & 3;
    hs[k] = uint(comp_info[c].h_samp_factor), vs[k] = uint(comp_info[c].v_samp_factor);
  }
  // (cap_mcu_at()'s blocks)
  auto blocks = [&]( uint m ) {
    const uint row = m / R, col = m % R;
    for( uint k=0; k<nbk; k++ ) {
      const uint c = cap_c[k];
      const uint x = one ? col : col*hs[k] + cap_bx[k], y = one ? row : row*vs[k] + cap_by[k];
      bp[k] = ( (x<cpw[c]) && (y<cph[c]) ) ? cpl[c] + (size_t(y)*cpw[c]+x)*64 : cap_junk;
    }
  };
  // (a progressive DC scan, first or refining: its blocks' DC >> al)
  const uint dcs = progressive_mode!=0, al = dcs ? uint(Al) : 0, drf = dcs && (Ah!=0);
  if( m0 && !ri ) {
    blocks( m0-1 );
    for( uint k=0; k<nbk; k++ ) pred[ci[k]] = int(bp[k][0]) >> al;
  }
  qword a = 0;
  uint n = 0;
  byte* p = o.data() + o.size();
  byte* pe = o.data() + o.cap;
  // l bits of v (l to 31)
  auto put = [&]( uint v, uint l ) {
    a = (a<<l) | v, n += l;
    while( n>=8 ) n -= 8, *p++ = byte( a >> n );
  };
  // symbol s of class d (0 DC, 1 AC), table t, and l bits of v after it
  auto sym = [&]( uint d, uint t, uint s, uint v, uint l ) -> uint {
    if( fq ) fq[ (d*4 + t)*256 + s ]++;
    if( cnt ) return 1;
    const uint sl = e_len[d][t][s];
    if( sl==0 ) return 0;
    put( (uint(e_code[d][t][s]) << l) | (v & ((1u<<l)-1)), sl+l );
    return 1;
  };
  for( uint m=m0; m<m1; m++ ) {
    if( ri && m>m0 && m%ri==0 ) {
      if( !cnt ) ends.push_back( qword(p - o.data()) << 16 | (a & ((1u<<n)-1)) << 8 | n );
      a = 0, n = 0, pred[0] = pred[1] = pred[2] = pred[3] = 0;
    }
    if( !cnt && size_t(pe-p) < 272*nbk ) {   // (a block's bits, at most 2,100)
      const size_t u = size_t(p - o.data());
      o.n = u, o.room( u + 272*nbk + (u>>1) );
      p = o.data() + u, pe = o.data() + o.cap;
    }
    blocks( m );
    for( uint k=0; k<nbk; k++ ) {
      const short* b = bp[k];
      if( dcs && drf ) {
        if( !cnt ) put( uint(b[0]>>al) & 1, 1 );
        continue;
      }
      const int v0 = int(b[0]) >> al, d = v0 - pred[ci[k]];
      pred[ci[k]] = v0;
      uint e = w_bitlen( uint(d<0 ? -d : d) );
      if( e>15 || !sym( 0, dt[k], e, d<0 ? uint(d-1) : uint(d), e ) ) return 0;
      if( dcs ) continue;
      const uint t = at[k];
      qword nz, on;
      w_masks( b, 1, 63, 0, nz, on );
      uint prev = 0, r;
      for( ; nz; nz &= nz-1 ) {
        const uint z = uint(__builtin_ctzll(nz));
        r = z-prev-1, prev = z;
        const int v = b[ jpeg_natural_order[z] ];
        for( ; r>15; r -= 16 ) if( !sym( 1, t, 0xF0, 0, 0 ) ) return 0;
        e = w_bitlen( uint(v<0 ? -v : v) );
        if( e>15 || !sym( 1, t, (r<<4)+e, v<0 ? uint(v-1) : uint(v), e ) ) return 0;
      }
      r = 63-prev;
      if( r>0 ) {
        if( w_zm ) { uint u = w_zm==1 ? r>>4 : (r-1)>>4; r -= 16*u; for( ; u; u-- ) if( !sym( 1, t, 0xF0, 0, 0 ) ) return 0; }
        if( r>0 && !sym( 1, t, 0, 0, 0 ) ) return 0;
      }
    }
  }
  if( !cnt ) o.n = size_t(p - o.data());
  *acc = a & ((qword(1)<<n)-1), *nb = n;
  return 1;
}

template<class H> void w_end_of_band( H& h, uint free, uint libjpeg ) {
  uint forced = (w_eobrun==0x7FFF);
  uint flush = h.eob_end( (forced || !free) ? int(forced) : -1, libjpeg );
  if( flush ) w_emit_eobrun( h );
}

// (z, o: the block's w_nat())
template<class H> void w_ac_first( H& h, const short* b, qword z, qword o, uint free ) {
  uint k,r,n,a,at,prev;
  int v;
  qword nz, one;
  at = w_actbl();
  w_zz( z, o, uint(Ss), uint(Se), nz, one );
  prev = uint(Ss)-1;
  for( ; nz; nz &= nz-1 ) {
    k = uint(__builtin_ctzll(nz));
    r = k-prev-1, prev = k;
    v = b[ jpeg_natural_order[k] ];
    a = uint( v<0 ? -v : v ) >> Al;
    w_emit_eobrun( h );
    while( r>15 ) { w_sym( h, 0, at, 0xF0 ); r -= 16; }
    n = w_bitlen(a);
    if( n>15 ) { w_err = 1; return; }
    w_symv( h, 0, at, (r<<4)+n, v<0 ? ~a : a, n );
  }
  r = uint(Se)-prev;
  if( r>0 ) {
    w_eobrun++;
    w_end_of_band( h, free, 0 );
  }
}

template<class H> void w_ac_refine( H& h, const short* b, qword z, qword o, uint free ) {
  uint k,r,a,at,eob,nbr,i,prev;
  int v;
  qword nz, one, br;
  at = w_actbl();
  w_zz( z, o, uint(Ss), uint(Se), nz, one );
  // (the last coefficient newly 1: no ZRL past it)
  eob = one ? 63-uint(__builtin_clzll(one)) : 0;
  // (the correction bits since the last symbol, the first the most
  // significant of br)
  r = 0; nbr = 0; br = 0; prev = uint(Ss)-1;
  for( ; nz; nz &= nz-1 ) {
    k = uint(__builtin_ctzll(nz));
    r += k-prev-1, prev = k;
    while( (r>15) && (k<=eob) ) {
      w_emit_eobrun( h );
      w_sym( h, 0, at, 0xF0 );
      r -= 16;
      w_putn( h, br, nbr );
      br = 0; nbr = 0;
    }
    v = b[ jpeg_natural_order[k] ];
    if( !(one>>k & 1) ) {
      a = uint( v<0 ? -v : v ) >> Al;
      br = (br<<1) | (a&1), nbr++;
      continue;
    }
    w_emit_eobrun( h );
    w_symv( h, 0, at, (r<<4)+1, v>=0, 1 );
    w_putn( h, br, nbr );
    br = 0; nbr = 0;
    r = 0;
  }
  r += uint(Se)-prev;
  if( (r>0) || (nbr>0) ) {
    w_eobrun++;
    if( w_nbe+nbr > sizeof(w_be) ) { w_err = 1; return; }
    for( i=0; i<nbr; i++ ) w_be[w_nbe++] = byte(br>>(nbr-1-i) & 1);
    w_end_of_band( h, free, w_nbe>937 );
  }
}

// (enc_scan()) the band, Ss..Se, as w_nat()'s bits
qword w_band;

// ---- (pjpg) an arithmetic-coded scan: libjpeg's jcarith.c -----------------
// The encoder makes no choices, so the host sees only put() and tail(); its
// sign and DC-refinement bits take the fixed bin (state 113 in jcarith.c, a
// fresh state 0 here: the same Qe, and neither ever changes its sense).

int  wa_c, wa_a, wa_sc, wa_zc, wa_ct, wa_buf;
int  wa_last[4];            // the DC predictions, per scan component
int  wa_dcx[4];             // the DC conditioning, per scan component
byte wa_dcs[16][64];
byte wa_acs[16][256];

template<class H> void wa_zeros( H& h ) { for( ; wa_zc>0; wa_zc-- ) h.put( 0 ); }
template<class H> void wa_byte( H& h, int b ) { h.put( byte(b) ); if( b==0xFF ) h.put( 0 ); }

// arith_encode
template<class H> void wa_enc( H& h, byte* st, int val ) {
  int sv = *st, qe = jaritab[ sv & 0x7F ], temp;
  byte nl = byte(qe & 0xFF), nm;
  qe >>= 8; nm = byte(qe & 0xFF); qe >>= 8;
  wa_a -= qe;
  if( val != (sv >> 7) ) {
    if( wa_a >= qe ) { wa_c += wa_a; wa_a = qe; }
    *st = byte( (sv & 0x80) ^ nl );
  } else {
    if( wa_a >= 0x8000 ) return;
    if( wa_a < qe ) { wa_c += wa_a; wa_a = qe; }
    *st = byte( (sv & 0x80) ^ nm );
  }
  do {
    wa_a <<= 1; wa_c <<= 1;
    if( --wa_ct==0 ) {
      temp = wa_c >> 19;
      if( temp > 0xFF ) {
        if( wa_buf >= 0 ) { wa_zeros( h ); wa_byte( h, wa_buf+1 ); }
        wa_zc += wa_sc; wa_sc = 0;
        wa_buf = temp & 0xFF;
      } else if( temp==0xFF ) {
        wa_sc++;
      } else {
        if( wa_buf==0 ) wa_zc++;
        else if( wa_buf >= 0 ) { wa_zeros( h ); wa_byte( h, wa_buf ); }
        if( wa_sc ) {
          wa_zeros( h );
          for( ; wa_sc>0; wa_sc-- ) { h.put( 0xFF ); h.put( 0 ); }
        }
        wa_buf = temp & 0xFF;
      }
      wa_c &= 0x7FFFF; wa_ct += 8;
    }
  } while( wa_a < 0x8000 );
}

void wa_start( void ) { wa_c = 0; wa_a = 0x10000; wa_sc = 0; wa_zc = 0; wa_ct = 11; wa_buf = -1; }

// start_pass's and emit_restart's statistics
void wa_reset( void ) {
  uint ci;
  for( ci=0; ci<uint(comps_in_scan); ci++ ) {
    uint c = cs_cmp[ci];
    if( (progressive_mode==0) || ((Ss==0) && (Ah==0)) ) {
      bzero( wa_dcs[ comp_info[c].dc_tbl_no & 15 ] );
      wa_last[ci] = 0; wa_dcx[ci] = 0;
    }
    if( (progressive_mode==0) || Se ) bzero( wa_acs[ comp_info[c].ac_tbl_no & 15 ] );
  }
}

// finish_pass
template<class H> void wa_finish( H& h ) {
  int temp;
  if( (temp = (wa_a - 1 + wa_c) & int(0xFFFF0000u)) < wa_c ) wa_c = temp + 0x8000;
  else wa_c = temp;
  wa_c <<= wa_ct;
  if( wa_c & int(0xF8000000u) ) {
    if( wa_buf >= 0 ) { wa_zeros( h ); wa_byte( h, wa_buf+1 ); }
    wa_zc += wa_sc; wa_sc = 0;
  } else {
    if( wa_buf==0 ) wa_zc++;
    else if( wa_buf >= 0 ) { wa_zeros( h ); wa_byte( h, wa_buf ); }
    if( wa_sc ) {
      wa_zeros( h );
      for( ; wa_sc>0; wa_sc-- ) { h.put( 0xFF ); h.put( 0 ); }
    }
  }
  if( wa_c & 0x7FFF800 ) {
    wa_zeros( h );
    wa_byte( h, (wa_c >> 19) & 0xFF );
    if( wa_c & 0x7F800 ) wa_byte( h, (wa_c >> 11) & 0xFF );
  }
  wa_zc = 0;
}

// Figure F.4 (with F.6-F.9): a DC difference, in the DC bins of table tbl
template<class H> void wa_dc( H& h, uint ci, uint tbl, int val ) {
  byte* st = wa_dcs[tbl] + wa_dcx[ci];
  int v, m, v2;
  if( (v = val - wa_last[ci])==0 ) { wa_enc( h, st, 0 ); wa_dcx[ci] = 0; return; }
  wa_last[ci] = val;
  wa_enc( h, st, 1 );
  if( v > 0 ) { wa_enc( h, st+1, 0 ); st += 2; wa_dcx[ci] = 4; }
  else { v = -v; wa_enc( h, st+1, 1 ); st += 3; wa_dcx[ci] = 8; }
  if( v > 0x8000 ) { w_err = 1; return; }   // (past the decoder's limit)
  m = 0;
  if( (v -= 1) ) {
    wa_enc( h, st, 1 ); m = 1; v2 = v;
    st = wa_dcs[tbl] + 20;
    while( v2 >>= 1 ) { wa_enc( h, st, 1 ); m <<= 1; st += 1; }
  }
  wa_enc( h, st, 0 );
  if( m < int((1u << arith_dc_L[tbl]) >> 1) ) wa_dcx[ci] = 0;
  else if( m > int((1u << arith_dc_U[tbl]) >> 1) ) wa_dcx[ci] += 8;
  st += 14;
  while( m >>= 1 ) wa_enc( h, st, (m & v) ? 1 : 0 );
}

// Figure F.5: the band ss..se of block b, each value's magnitude >> al
// (encode_mcu's AC part, encode_mcu_AC_first)
template<class H> void wa_ac( H& h, const short* b, uint tbl, int ss, int se, int al ) {
  int ke, k, v, v2, m, sign;
  byte* st;
  byte fb;
  for( ke=se; ke>0; ke-- ) { v = b[ jpeg_natural_order[ke] ]; if( (v<0 ? -v : v) >> al ) break; }
  for( k=ss; k<=ke; k++ ) {
    st = wa_acs[tbl] + 3*(k-1);
    wa_enc( h, st, 0 );
    for(;;) {
      v = b[ jpeg_natural_order[k] ];
      sign = v < 0; if( sign ) v = -v;
      if( v >>= al ) break;
      wa_enc( h, st+1, 0 ); st += 3; k++;
    }
    wa_enc( h, st+1, 1 );
    fb = 0; wa_enc( h, &fb, sign );
    st += 2;
    if( v > 0x8000 ) { w_err = 1; return; }   // (past the decoder's limit)
    m = 0;
    if( (v -= 1) ) {
      wa_enc( h, st, 1 ); m = 1; v2 = v;
      if( v2 >>= 1 ) {
        wa_enc( h, st, 1 ); m <<= 1;
        st = wa_acs[tbl] + ( (k <= int(arith_ac_K[tbl])) ? 189 : 217 );
        while( v2 >>= 1 ) { wa_enc( h, st, 1 ); m <<= 1; st += 1; }
      }
    }
    wa_enc( h, st, 0 );
    st += 14;
    while( m >>= 1 ) wa_enc( h, st, (m & v) ? 1 : 0 );
  }
  if( k <= se ) wa_enc( h, wa_acs[tbl] + 3*(k-1), 1 );
}

// Figure G.10 (encode_mcu_AC_refine)
template<class H> void wa_ac_refine( H& h, const short* b, uint tbl ) {
  int ke, kex, k, v, sign;
  byte* st;
  byte fb;
  for( ke=int(Se); ke>0; ke-- ) { v = b[ jpeg_natural_order[ke] ]; if( (v<0 ? -v : v) >> Al ) break; }
  for( kex=ke; kex>0; kex-- ) { v = b[ jpeg_natural_order[kex] ]; if( (v<0 ? -v : v) >> Ah ) break; }
  for( k=int(Ss); k<=ke; k++ ) {
    st = wa_acs[tbl] + 3*(k-1);
    if( k > kex ) wa_enc( h, st, 0 );
    for(;;) {
      v = b[ jpeg_natural_order[k] ];
      sign = v < 0; if( sign ) v = -v;
      if( v >>= Al ) {
        if( v >> 1 ) wa_enc( h, st+2, v & 1 );            // previously nonzero
        else { wa_enc( h, st+1, 1 ); fb = 0; wa_enc( h, &fb, sign ); }
        break;
      }
      wa_enc( h, st+1, 0 ); st += 3; k++;
    }
  }
  if( k <= int(Se) ) wa_enc( h, wa_acs[tbl] + 3*(k-1), 1 );
}

// a gap's MCUs: whether the scan's gap gi starts at m, then 1 if it is
// one a writer can take (it ends after it starts, at a restart marker, or
// at the scan's end; a resynchronising one, version 23, before the scan's
// end of a Huffman-coded scan without restart markers), and m the MCU
// before the one it resumes at
template<class H> uint w_gap( H& h, uint& gi, uint& m, uint mcus, uint ri ) {
  const pj_gap& g = w_gp[gi];
  if( g.rs ) { if( (g.mr<=m) || (g.mr>=mcus) || ri || arith_code || !g.pre || (g.pre>255) ) return 0; }
  else if( (g.mr<=m) || (g.mr>mcus) || ((g.mr<mcus) && (!ri || (g.mr % ri))) ) return 0;
  h.gap( g );
  m = g.mr - 1;
  gi++;
  return 1;
}

template<class H> uint enc_scan_ar( H& h ) {
  uint m,mcus,mend,ri,blkn,c,ci,gi,fresh;
  byte fb;
  if( h.ph==1 ) return 1;    // (no end-of-band decisions, no tables to count)
  w_err = 0;
  wa_start(); wa_reset();
  mcus = MCUs_per_row * MCU_rows_in_scan;
  // (pjpg) a cut scan: its whole MCUs, and no flush: the bytes the coder
  // holds back (its register, the byte it buffers, the 0xFF and zero bytes
  // it stacks) hang on what came after, and the tail is the rest
  mend = mcus;
  if( w_cut ) { if( w_cut-1 > mcus ) return 0; mend = w_cut-1; }
  ri = restart_interval;
  gi = 0; fresh = 0;   // (fresh: after a gap, the coder has coded nothing)
  for( m=0; m<mend; m++ ) {
    if( ri && m && (m%ri==0) ) {
      if( !fresh ) wa_finish( h );
      for( uint f=h.rst(); f; f-- ) h.put( 0xFF );   // (fill bytes, version 27)
      h.put( 0xFF );
      h.put( byte(0xD0 + ((m/ri-1)&7)) );
      wa_start(); wa_reset();
      fresh = 0;
    }
    if( (gi<w_ngp) && (w_gp[gi].ms==m) ) {
      if( !w_gap( h, gi, m, mcus, ri ) ) return 0;
      fresh = 1;
      continue;
    }
    h.at_mcu( m );
    cap_mcu_at( m / MCUs_per_row, m % MCUs_per_row );
    for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
      ci = uint(MCU_membership[blkn]);
      c = cap_c[blkn];
      const short* b = cblk[blkn];
      if( !progressive_mode ) {
        wa_dc( h, ci, uint(comp_info[c].dc_tbl_no)&15, b[0] );
        wa_ac( h, b, uint(comp_info[c].ac_tbl_no)&15, 1, 63, 0 );
      } else if( Ss==0 ) {
        if( Ah==0 ) wa_dc( h, ci, uint(comp_info[c].dc_tbl_no)&15, b[0]>>Al );
        else { fb = 0; wa_enc( h, &fb, (b[0]>>Al) & 1 ); }
      }
      else if( Ah==0 ) wa_ac( h, b, uint(comp_info[c].ac_tbl_no)&15, int(Ss), int(Se), int(Al) );
      else wa_ac_refine( h, b, uint(comp_info[c].ac_tbl_no)&15 );
    }
    if( w_err ) return 0;
  }
  if( gi!=w_ngp ) return 0;   // (a gap the scan does not reach)
  if( !w_cut && !fresh ) wa_finish( h );
  h.tail();
  return !w_err;
}

// ---- (pjpg) a lossless scan: libjpeg-turbo's jclhuff.c ----------------------
// Each sample's difference from its prediction (entropy.inc's ll_pred()),
// modulo 2^16: its magnitude's category with the DC table (16 for 32768,
// with no bits), then the bits.
template<class H> uint enc_scan_ll( H& h ) {
  uint m,mcus,mend,ri,rst,blkn,c,n,v,row,col,x,y,tbl,d;
  int pr,dv;
  w_acc = 0; w_nbits = 0; w_err = 0; w_eobrun = 0; w_nbe = 0;
  if( w_ngp ) return 0;   // (no gaps in a lossless scan)
  mcus = MCUs_per_row * MCU_rows_in_scan;
  ri = restart_interval;
  if( ri % MCUs_per_row ) return 0;
  mend = mcus;   // (a cut scan: its whole MCUs, as enc_scan())
  if( w_cut ) { if( w_cut-1 > mcus ) return 0; mend = w_cut-1; }
  rst = 0;
  for( m=0; m<mend; m++ ) {
    if( ri && m && (m%ri==0) ) {
      n = w_pad_len();
      v = h.pad( n );
      w_put( h, v, n );
      for( uint f=h.rst(); f; f-- ) h.put( 0xFF );   // (fill bytes, version 27)
      h.put( 0xFF );
      h.put( byte(0xD0 + (rst&7)) );
      rst++;
    }
    row = m / MCUs_per_row; col = m % MCUs_per_row;
    for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
      c = cap_c[blkn];
      x = col; y = row;   // (as cap_mcu_at())
      if( comps_in_scan>1 ) {
        x = col*uint(comp_info[c].h_samp_factor) + cap_bx[blkn];
        y = row*uint(comp_info[c].v_samp_factor) + cap_by[blkn];
      }
      if( (x>=cpw[c]) || (y>=cph[c]) ) return 0;
      const word* p = (const word*)cpl[c];
      pr = ll_pred( p, cpw[c], x, y, ll_first( c, y ), Ss, data_precision, Al );
      d = uint( int(p[size_t(y)*cpw[c]+x]) - pr ) & 0xFFFF;
      tbl = uint(comp_info[c].dc_tbl_no) & 3;
      if( d==0x8000 ) { w_sym( h, 1, tbl, 16 ); continue; }
      dv = d>=0x8000 ? int(d) - 0x10000 : int(d);
      n = w_bitlen( uint(dv<0 ? -dv : dv) );
      w_sym( h, 1, tbl, n );
      w_put( h, dv<0 ? uint(dv-1) : uint(dv), n );
    }
    if( w_err ) return 0;
  }
  if( !w_cut ) {
    n = w_pad_len();
    v = h.pad( n );
    w_put( h, v, n );
  } else w_nbits = 0;
  h.tail();
  return !w_err;
}

template<class H> uint enc_scan( H& h ) {
  uint m,mcus,ri,blkn,c,ci,n,v,iend,free,acs,gi,cv,xm;
  int pred[4] = {0,0,0,0};
  qword cz,co,xz,xo;
  if( !scan_ready ) return 0;
  if( !cap_scan_begin() ) return 0;
  if( sof_ls ) return w_ngp ? 0 : enc_scan_ls( h );   // (jls.inc; no gaps)
  if( sof_lossless ) return enc_scan_ll( h );
  if( arith_code ) return enc_scan_ar( h );
  w_acc = 0; w_nbits = 0; w_err = 0; w_eobrun = 0; w_nbe = 0;
  mcus = MCUs_per_row * MCU_rows_in_scan;
  ri = restart_interval;
  gi = 0;
  acs = progressive_mode && (Ss>0);
  w_band = acs ? w_band_of() : 0;
  // (a progressive AC scan, of one component, a block an MCU: cz, co the
  // block's w_nat() (cv), xz, xo the next block's, made for the block before
  // (xm its index, or none))
  cz = co = xz = xo = 0; xm = ~0u;
  uint mend = mcus;
  if( w_cut ) { if( w_cut-1 > mcus ) return 0; mend = w_cut-1; }
  m = 0;
  // (the decompressor's: a sequential scan's MCUs by ranges, in threads;
  // a progressive AC scan's in its second pass, from the states its first
  // pass took at the ranges' starts)
  if( (!progressive_mode || (Ss==0)) && !w_ngp && !w_cut && h.seq_all( mend ) ) {
    if( w_err ) return 0;
    m = mend;
  }
  if( acs && (blocks_in_MCU==1) && !w_ngp && !w_cut && h.prog_all( mend ) ) {
    if( w_err ) return 0;
    m = mend;
  }
  for( ; m<mend; m++ ) {
    if( ri && m && (m%ri==0) ) {
      w_emit_eobrun( h );
      n = w_pad_len();
      v = h.pad( n );
      w_put( h, v, n );
      for( uint f=h.rst(); f; f-- ) h.put( 0xFF );   // (fill bytes, version 27)
      h.put( 0xFF );
      h.put( byte(0xD0 + ((m/ri-1)&7)) );
      pred[0] = pred[1] = pred[2] = pred[3] = 0;
    }
    if( (gi<w_ngp) && (w_gp[gi].ms==m) ) {
      w_eobrun = 0; w_nbe = 0; w_nbits = 0;   // (the gap's bytes hold them)
      if( !w_gap( h, gi, m, mcus, ri ) ) return 0;
      if( w_gp[gi-1].rs ) {   // (resynchronising: its last byte's first bits the gap's)
        uint rb = w_bitlen( w_gp[gi-1].pre ) - 1;
        w_acc = w_gp[gi-1].pre & ((1u<<rb)-1); w_nbits = rb;
        for( ci=0; ci<4; ci++ ) pred[ci] = w_gp[gi-1].dcp[ci];   // (version 25; before, 0)
      }
      continue;
    }
    h.at_mcu( m );
    cap_mcu_at( m / MCUs_per_row, m % MCUs_per_row );
    free = 0; cv = 0;
    if( acs && (blocks_in_MCU==1) ) {
      if( xm==m ) cz = xz, co = xo;
      else w_nat( cblk[0], uint(Ss), uint(Se), uint(Al), cz, co );
      cv = 1; xm = ~0u;
      iend = ri ? (m/ri+1)*ri : mcus;
      if( iend>mcus ) iend = mcus;
      // (free: whether the next block emits no symbol of its own, and can
      // only extend a run)
      if( m+1<iend ) {
        const uint c0 = cs_cmp[0], row = (m+1) / MCUs_per_row, col = (m+1) % MCUs_per_row;
        if( (col>=cpw[c0]) || (row>=cph[c0]) ) free = 1;
        else {
          w_nat( cpl[c0] + (size_t(row)*cpw[c0]+col)*64, uint(Ss), uint(Se), uint(Al), xz, xo );
          xm = m+1;
          free = ( (Ah==0 ? xz : xo) & w_band ) == 0;
        }
      }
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
      else {
        if( !cv ) w_nat( b, uint(Ss), uint(Se), uint(Al), cz, co );
        if( Ah==0 ) w_ac_first( h, b, cz, co, free );
        else w_ac_refine( h, b, cz, co, free );
      }
    }
    if( w_err ) return 0;
  }
  if( gi!=w_ngp ) return 0;   // (a gap the scan does not reach)
  w_emit_eobrun( h );
  if( !w_cut ) {
    n = w_pad_len();
    v = h.pad( n );
    w_put( h, v, n );
  } else w_nbits = 0;
  h.tail();
  return !w_err;
}
