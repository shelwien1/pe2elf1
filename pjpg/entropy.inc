
//=============================================================================
// Entropy-coded scan parsing: Huffman and arithmetic.
//
// Ported from the libjpeg-derived 002_djpeg tree -- huff_bit_buffer.inc,
// huff_macro.inc, huff_decode.inc, huff_make_d_derived_tbl.inc,
// huff_start_pass.inc, huff_decode_mcu{,_DC,_DCr,_AC,_ACr}.inc, arith.inc,
// arith_tab.inc, decodeMCU_ari.inc and per_scan_setup.inc.
//
// Two deliberate differences, both because pjpg parses rather than decodes:
//
//  * djpeg reads the whole file into memory and the bit reader walks
//    next_input_byte.  pjpg is a single forward pass, so fill_bit_buffer() and
//    the arithmetic decoder's byte fetch pull from the coroutine input instead,
//    doing the FF00 unstuffing and marker detection inline.
//
//  * There is no coefficient array.  Nothing is reconstructed, so coefficient
//    values are discarded -- except that a progressive refinement scan's
//    bitstream shape depends on WHICH coefficients are already nonzero.  That
//    one bit per coefficient is all this keeps: 8 bytes per block instead of
//    the 128 a JBLOCK costs.  See nz_get/nz_set.
//=============================================================================

enum { HUFF_LOOKAHEAD = 8 };

static constexpr int e_bmask[17] = {
  0x0000,0x0001,0x0003,0x0007,0x000F,0x001F,0x003F,0x007F,
  0x00FF,0x01FF,0x03FF,0x07FF,0x0FFF,0x1FFF,0x3FFF,0x7FFF,0xFFFF
};

// libjpeg's d_derived_tbl
struct d_tbl {
  int  maxcode[18];
  int  valoffset[17];
  JHUFF_TBL* pub;
  byte look_nbits[1<<HUFF_LOOKAHEAD];
  byte look_sym[1<<HUFF_LOOKAHEAD];
};

d_tbl dtbl[2][4];          // [0]=DC, [1]=AC
byte  dtbl_ok[2][4];
byte  e_len[2][4][256];    // (pjpg) the encoder's view: code length by symbol, 0 none
word  e_code[2][4][256];   //        and the code

// ---- bit reader -------------------------------------------------------------

uint e_buf;                // bit buffer, bits held in the low e_bits
int  e_bits;
uint e_marker;             // marker that ended the entropy segment (0 = none)
uint e_eof;
uint e_short;              // ran out of data inside the segment
uint e_pad;                // consecutive MCUs decoded from padding, not data
enum { E_PAD_LIMIT = 1<<20 };
uint e_bytes;              // entropy bytes consumed, for reporting

void bits_init( void ) { e_buf=0; e_bits=0; e_marker=0; e_eof=0; e_short=0; }

// libjpeg's jpeg_fill_bit_buffer, reading through the coroutine rather than a
// memory buffer.  FF 00 is a stuffed FF, a run of FF is fill, and FF followed
// by anything else is the marker that ends this entropy segment.
uint fill_bit_buffer( int nbits ) {
  uint c;
  if( e_marker==0 && e_eof==0 ) {
    while( e_bits < (32-7) ) {
      c = get();
      if( c==uint(-1) ) { e_eof=1; break; }
      e_bytes++;
      if( c==0xFF ) {
        do {
          c = get();
          if( c==uint(-1) ) { e_eof=1; break; }
          e_bytes++;
        } while( c==0xFF );
        if( e_eof ) break;
        if( c==0 ) c = 0xFF;
        else { e_marker = c; break; }     // a real marker: no more bytes
      }
      e_buf = (e_buf<<8) | c;
      e_bits += 8;
    }
  }
  if( (e_marker || e_eof) && (nbits > e_bits) ) {
    // libjpeg pads with zeroes and carries on so the rest of the scan still
    // walks; pjpg records it so the scan can be reported as short.
    e_short = 1;
    e_buf <<= (32-7) - e_bits;
    e_bits = 32-7;
  }
  return 1;
}

uint get_bits( int n ) {
  if( (n<=0) || (n>16) ) return 0;          // no valid JPEG field is wider
  if( e_bits < n ) fill_bit_buffer( n );
  e_bits -= n;
  return (e_buf >> e_bits) & uint(e_bmask[n]);
}
uint peek_bits( int n ) {
  if( (n<=0) || (n>16) ) return 0;
  if( e_bits < n ) fill_bit_buffer( n );
  return (e_buf >> (e_bits-n)) & uint(e_bmask[n]);
}
void drop_bits( int n ) { e_bits -= n; }

// libjpeg's jpeg_huff_decode: the slow path for codes longer than the lookahead
int huff_decode_slow( d_tbl& t, int min_bits ) {
  int l,code;
  l = min_bits;
  code = int( get_bits(l) );
  while( code > t.maxcode[l] ) {
    code <<= 1;
    code |= int( get_bits(1) );
    l++;
    if( l>17 ) break;
  }
  if( l>16 ) return 0;                 // corrupt: libjpeg fakes a zero
  return t.pub->huffval[ code + t.valoffset[l] ];
}

// libjpeg's HUFF_DECODE macro
int huff_decode( d_tbl& t ) {
  int nb,look;
  if( e_bits < HUFF_LOOKAHEAD ) {
    fill_bit_buffer( 0 );
    if( e_bits < HUFF_LOOKAHEAD ) return huff_decode_slow( t, 1 );
  }
  look = int( peek_bits(HUFF_LOOKAHEAD) );
  nb = t.look_nbits[look];
  if( nb!=0 ) { drop_bits(nb); return t.look_sym[look]; }
  return huff_decode_slow( t, HUFF_LOOKAHEAD+1 );
}

#define HUFF_EXTEND(x,s) ( ((x) <= e_bmask[(s)-1]) ? ((x) - e_bmask[s]) : (x) )

// ---- derived tables ---------------------------------------------------------

// libjpeg's jpeg_make_d_derived_tbl.  Returns 0 on a table pjpg has already
// rejected or that is internally inconsistent, rather than exit()ing.
uint make_derived( uint isDC, uint tblno ) {
  JHUFF_TBL* htbl;
  d_tbl* t;
  int p,i,l,si,lookbits,ctr;
  uint code;
  char  huffsize[257];
  uint  huffcode[257];

  if( tblno>=4 ) return 0;
  htbl = isDC ? &dc_huff_tbl_ptrs[tblno] : &ac_huff_tbl_ptrs[tblno];
  if( htbl->sent_table==0 ) {
    // never defined by a DHT: as libjpeg-turbo, the standard table (T.81
    // K.3) for table 0 or 1 -- Motion JPEG frames leave those out
    if( tblno>=2 ) return 0;
    const pj::jstd_huff& s = pj::jstd_huffs[isDC?0:1][tblno];
    htbl->bits[0] = 0;
    for( l=1; l<=16; l++ ) htbl->bits[l] = s.p[l-1];
    memcpy( htbl->huffval, s.p+16, size_t(s.n-16) );
    htbl->sent_table = 1;
  }
  t = &dtbl[isDC?0:1][tblno];
  t->pub = htbl;

  for( l=1,p=0; l<=16; l++ ) {
    i = htbl->bits[l];
    if( (i<0) || (p+i>256) ) return 0;
    while( i-- ) huffsize[p++] = char(l);
  }
  huffsize[p] = 0;

  code = 0; si = huffsize[0]; p = 0;
  while( huffsize[p] ) {
    while( huffsize[p]==si ) { huffcode[p++] = code; code++; }
    if( code >= (1u<<si) ) return 0;
    code <<= 1; si++;
  }

  p = 0;
  for( l=1; l<=16; l++ ) {
    if( htbl->bits[l] ) {
      t->valoffset[l] = int(p) - int(huffcode[p]);
      p += htbl->bits[l];
      t->maxcode[l] = int(huffcode[p-1]);
    } else t->maxcode[l] = -1;
  }
  t->maxcode[17] = 0xFFFFF;

  bzero( t->look_nbits );
  p = 0;
  for( l=1; l<=HUFF_LOOKAHEAD; l++ ) {
    for( i=1; i<=htbl->bits[l]; i++,p++ ) {
      lookbits = int( huffcode[p] << (HUFF_LOOKAHEAD-l) );
      for( ctr=1<<(HUFF_LOOKAHEAD-l); ctr>0; ctr-- ) {
        t->look_nbits[lookbits] = byte(l);
        t->look_sym[lookbits] = htbl->huffval[p];
        lookbits++;
      }
    }
  }
  // libjpeg's final check: a DC table may only carry symbols 0..15, since the
  // symbol IS the magnitude category.  Without this a corrupt table yields
  // get_bits(200) and the bit counter leaves any sane range.
  if( isDC ) {
    int k, nsym = 0;
    for( l=1; l<=16; l++ ) nsym += htbl->bits[l];
    for( k=0; k<nsym; k++ ) if( htbl->huffval[k] > (sof_lossless ? 16 : 15) ) return 0;
  }

  // (pjpg) the same table as libjpeg's encoder derives it (jcmaster's
  // jpeg_make_c_derived_tbl): code and length by symbol, for the scan writer
  bzero( e_len[isDC?0:1][tblno] );
  for( i=0; huffsize[i]; i++ ) {
    e_len [isDC?0:1][tblno][ htbl->huffval[i] ] = byte( huffsize[i] );
    e_code[isDC?0:1][tblno][ htbl->huffval[i] ] = word( huffcode[i] );
  }

  dtbl_ok[isDC?0:1][tblno] = 1;
  return 1;
}

// ---- per-coefficient nonzero bitmap ----------------------------------------
// One qword per block, bit k set once the coefficient at zigzag index k is
// nonzero.  This is the whole of what a progressive refinement scan needs to
// know about the scans before it.  Indexing by the zigzag index k rather than
// jpeg_natural_order[k] is a consistent relabelling: every access goes through
// the same permutation.

qword* nzmap[4];
uint   nz_blocks[4];
uint   nz_on;

void nz_free( void ) {
  uint c;
  for( c=0; c<4; c++ ) { if( nzmap[c] ) free(nzmap[c]); nzmap[c]=0; nz_blocks[c]=0; }
  nz_on = 0;
}

enum { NZ_MAX_BYTES = 1u<<28 };     // 256 MB ceiling for the whole image

uint nz_alloc( void ) {
  uint c; qword need;
  nz_free();
  need = 0;
  for( c=0; c<uint(num_components); c++ ) need += qword(comp_info[c].blocks_total)*8;
  if( (need==0) || (need>NZ_MAX_BYTES) ) return 0;
  for( c=0; c<uint(num_components); c++ ) {
    nz_blocks[c] = comp_info[c].blocks_total;
    nzmap[c] = (qword*)calloc( nz_blocks[c]?nz_blocks[c]:1, 8 );
    if( nzmap[c]==0 ) { nz_free(); pjpg_fw::mem_short_ = true; return 0; }
  }
  nz_on = 1;
  return 1;
}

uint  nz_ci;        // component index (into comp_info) of the current block
uint  nz_pos;       // block index within that component
qword nz_cur;       // its bits, loaded before a refinement block

void nz_load( void ) {
  nz_cur = ( nz_on && (nz_ci<4) && nzmap[nz_ci] && (nz_pos<nz_blocks[nz_ci]) )
           ? nzmap[nz_ci][nz_pos] : 0;
}
void nz_store( void ) {
  if( nz_on && (nz_ci<4) && nzmap[nz_ci] && (nz_pos<nz_blocks[nz_ci]) )
    nzmap[nz_ci][nz_pos] = nz_cur;
}

// ---- scan state -------------------------------------------------------------

int  last_dc_val[4];
uint EOBRUN;
uint restarts_to_go;
uint e_blocks;              // blocks decoded in this scan
uint e_mcus;                // MCUs decoded in this scan
uint n_rst_seen;
// (pjpg, version 52) capturing a Huffman scan whose restart markers follow
// another interval than the DRI's: the intervals tried (rix_c, ascending, to
// rix_n) until its first restart settles it (rix_check())
uint f_rix;                 // (compressing) try them
uint rix_c[6], rix_n;

d_tbl* dc_cur[10];          // per MCU block, as libjpeg's dc_cur_tbls
d_tbl* ac_cur[10];

// ---- Huffman MCU decoders ---------------------------------------------------
// Each returns 0 only when the scan cannot continue.

// libjpeg's decode_mcu (baseline / extended sequential)
uint dec_mcu_seq( void ) {
  uint blkn;
  int  s,k,r;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    uint ci = uint(MCU_membership[blkn]);
    s = huff_decode( *dc_cur[blkn] );
    if( s ) { r = int(get_bits(s)); s = HUFF_EXTEND(r,s); }
    s += last_dc_val[ci];
    last_dc_val[ci] = s;
    for( k=1; k<64; k++ ) {
      s = huff_decode( *ac_cur[blkn] );
      r = s>>4; s &= 15;
      if( s ) { k += r; (void)get_bits(s); }
      else { if( r!=15 ) break; k += 15; }
    }
    e_blocks++;
  }
  return 1;
}

// libjpeg's decode_mcu_DC_first
uint dec_mcu_dc_first( void ) {
  uint blkn;
  int  s,r;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    uint ci = uint(MCU_membership[blkn]);
    s = huff_decode( *dc_cur[blkn] );
    if( s ) { r = int(get_bits(s)); s = HUFF_EXTEND(r,s); }
    s += last_dc_val[ci];
    last_dc_val[ci] = s;
    e_blocks++;
  }
  return 1;
}

// libjpeg's decode_mcu_DC_refine: one bit per block, unconditionally
uint dec_mcu_dc_refine( void ) {
  uint blkn;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) { (void)get_bits(1); e_blocks++; }
  return 1;
}

// libjpeg's decode_mcu_AC_first.  Always one block per MCU.
uint dec_mcu_ac_first( void ) {
  int s,k,r;
  if( EOBRUN>0 ) { EOBRUN--; e_blocks++; return 1; }
  nz_load();
  for( k=int(Ss); k<=int(Se); k++ ) {
    s = huff_decode( *ac_cur[0] );
    r = s>>4; s &= 15;
    if( s ) {
      k += r;
      (void)get_bits(s);
      if( (k>=0) && (k<64) ) nz_cur |= qword(1)<<k;   // now nonzero
    } else {
      if( r==15 ) { k += 15; }
      else {
        EOBRUN = 1u<<r;
        if( r ) EOBRUN += get_bits(r);
        EOBRUN--;
        break;
      }
    }
  }
  nz_store();
  e_blocks++;
  return 1;
}

// libjpeg's decode_mcu_AC_refine.  The bitstream shape depends only on which
// coefficients are already nonzero, which is exactly what nz_cur holds.
uint dec_mcu_ac_refine( void ) {
  int s,k,r;
  nz_load();
  k = int(Ss);
  if( EOBRUN==0 ) {
    for( ; k<=int(Se); k++ ) {
      s = huff_decode( *ac_cur[0] );
      r = s>>4; s &= 15;
      if( s ) {
        (void)get_bits(1);              // sign of the newly nonzero coefficient
        s = 1;
      } else {
        if( r!=15 ) {
          EOBRUN = 1u<<r;
          if( r ) EOBRUN += get_bits(r);
          break;                        // the EOB logic below finishes the block
        }
      }
      // advance over already-nonzero coefficients (each takes a correction
      // bit) and r still-zero ones
      while( k<=int(Se) ) {
        if( (nz_cur>>k) & 1 ) {
          (void)get_bits(1);            // correction bit
        } else {
          if( r==0 ) break;
          r--;
        }
        k++;
      }
      // libjpeg lands an overrun on jpeg_natural_order[64..79], all of which
      // are 63; under this relabelling that is coefficient 63.
      if( s ) nz_cur |= qword(1) << ((k>=0 && k<64) ? k : 63);
    }
  }
  if( EOBRUN>0 ) {
    for( ; k<=int(Se); k++ ) if( (nz_cur>>k)&1 ) (void)get_bits(1);
    EOBRUN--;
  }
  nz_store();
  e_blocks++;
  return 1;
}

// The QM-coder probability estimation table, verbatim from djpeg's
// arith_tab.inc (JPEG T.81 Table D.3): Qe, next-MPS, switch, next-LPS packed.
static constexpr int jaritab[113] = {
   (((int)0x5a1d << 16) | ((int)1 << 8) | ((int)1 << 7) | 1),
   (((int)0x2586 << 16) | ((int)2 << 8) | ((int)0 << 7) | 14),
   (((int)0x1114 << 16) | ((int)3 << 8) | ((int)0 << 7) | 16),
   (((int)0x080b << 16) | ((int)4 << 8) | ((int)0 << 7) | 18),
   (((int)0x03d8 << 16) | ((int)5 << 8) | ((int)0 << 7) | 20),
   (((int)0x01da << 16) | ((int)6 << 8) | ((int)0 << 7) | 23),
   (((int)0x00e5 << 16) | ((int)7 << 8) | ((int)0 << 7) | 25),
   (((int)0x006f << 16) | ((int)8 << 8) | ((int)0 << 7) | 28),
   (((int)0x0036 << 16) | ((int)9 << 8) | ((int)0 << 7) | 30),
   (((int)0x001a << 16) | ((int)10 << 8) | ((int)0 << 7) | 33),
   (((int)0x000d << 16) | ((int)11 << 8) | ((int)0 << 7) | 35),
   (((int)0x0006 << 16) | ((int)12 << 8) | ((int)0 << 7) | 9),
   (((int)0x0003 << 16) | ((int)13 << 8) | ((int)0 << 7) | 10),
   (((int)0x0001 << 16) | ((int)13 << 8) | ((int)0 << 7) | 12),
   (((int)0x5a7f << 16) | ((int)15 << 8) | ((int)1 << 7) | 15),
   (((int)0x3f25 << 16) | ((int)16 << 8) | ((int)0 << 7) | 36),
   (((int)0x2cf2 << 16) | ((int)17 << 8) | ((int)0 << 7) | 38),
   (((int)0x207c << 16) | ((int)18 << 8) | ((int)0 << 7) | 39),
   (((int)0x17b9 << 16) | ((int)19 << 8) | ((int)0 << 7) | 40),
   (((int)0x1182 << 16) | ((int)20 << 8) | ((int)0 << 7) | 42),
   (((int)0x0cef << 16) | ((int)21 << 8) | ((int)0 << 7) | 43),
   (((int)0x09a1 << 16) | ((int)22 << 8) | ((int)0 << 7) | 45),
   (((int)0x072f << 16) | ((int)23 << 8) | ((int)0 << 7) | 46),
   (((int)0x055c << 16) | ((int)24 << 8) | ((int)0 << 7) | 48),
   (((int)0x0406 << 16) | ((int)25 << 8) | ((int)0 << 7) | 49),
   (((int)0x0303 << 16) | ((int)26 << 8) | ((int)0 << 7) | 51),
   (((int)0x0240 << 16) | ((int)27 << 8) | ((int)0 << 7) | 52),
   (((int)0x01b1 << 16) | ((int)28 << 8) | ((int)0 << 7) | 54),
   (((int)0x0144 << 16) | ((int)29 << 8) | ((int)0 << 7) | 56),
   (((int)0x00f5 << 16) | ((int)30 << 8) | ((int)0 << 7) | 57),
   (((int)0x00b7 << 16) | ((int)31 << 8) | ((int)0 << 7) | 59),
   (((int)0x008a << 16) | ((int)32 << 8) | ((int)0 << 7) | 60),
   (((int)0x0068 << 16) | ((int)33 << 8) | ((int)0 << 7) | 62),
   (((int)0x004e << 16) | ((int)34 << 8) | ((int)0 << 7) | 63),
   (((int)0x003b << 16) | ((int)35 << 8) | ((int)0 << 7) | 32),
   (((int)0x002c << 16) | ((int)9 << 8) | ((int)0 << 7) | 33),
   (((int)0x5ae1 << 16) | ((int)37 << 8) | ((int)1 << 7) | 37),
   (((int)0x484c << 16) | ((int)38 << 8) | ((int)0 << 7) | 64),
   (((int)0x3a0d << 16) | ((int)39 << 8) | ((int)0 << 7) | 65),
   (((int)0x2ef1 << 16) | ((int)40 << 8) | ((int)0 << 7) | 67),
   (((int)0x261f << 16) | ((int)41 << 8) | ((int)0 << 7) | 68),
   (((int)0x1f33 << 16) | ((int)42 << 8) | ((int)0 << 7) | 69),
   (((int)0x19a8 << 16) | ((int)43 << 8) | ((int)0 << 7) | 70),
   (((int)0x1518 << 16) | ((int)44 << 8) | ((int)0 << 7) | 72),
   (((int)0x1177 << 16) | ((int)45 << 8) | ((int)0 << 7) | 73),
   (((int)0x0e74 << 16) | ((int)46 << 8) | ((int)0 << 7) | 74),
   (((int)0x0bfb << 16) | ((int)47 << 8) | ((int)0 << 7) | 75),
   (((int)0x09f8 << 16) | ((int)48 << 8) | ((int)0 << 7) | 77),
   (((int)0x0861 << 16) | ((int)49 << 8) | ((int)0 << 7) | 78),
   (((int)0x0706 << 16) | ((int)50 << 8) | ((int)0 << 7) | 79),
   (((int)0x05cd << 16) | ((int)51 << 8) | ((int)0 << 7) | 48),
   (((int)0x04de << 16) | ((int)52 << 8) | ((int)0 << 7) | 50),
   (((int)0x040f << 16) | ((int)53 << 8) | ((int)0 << 7) | 50),
   (((int)0x0363 << 16) | ((int)54 << 8) | ((int)0 << 7) | 51),
   (((int)0x02d4 << 16) | ((int)55 << 8) | ((int)0 << 7) | 52),
   (((int)0x025c << 16) | ((int)56 << 8) | ((int)0 << 7) | 53),
   (((int)0x01f8 << 16) | ((int)57 << 8) | ((int)0 << 7) | 54),
   (((int)0x01a4 << 16) | ((int)58 << 8) | ((int)0 << 7) | 55),
   (((int)0x0160 << 16) | ((int)59 << 8) | ((int)0 << 7) | 56),
   (((int)0x0125 << 16) | ((int)60 << 8) | ((int)0 << 7) | 57),
   (((int)0x00f6 << 16) | ((int)61 << 8) | ((int)0 << 7) | 58),
   (((int)0x00cb << 16) | ((int)62 << 8) | ((int)0 << 7) | 59),
   (((int)0x00ab << 16) | ((int)63 << 8) | ((int)0 << 7) | 61),
   (((int)0x008f << 16) | ((int)32 << 8) | ((int)0 << 7) | 61),
   (((int)0x5b12 << 16) | ((int)65 << 8) | ((int)1 << 7) | 65),
   (((int)0x4d04 << 16) | ((int)66 << 8) | ((int)0 << 7) | 80),
   (((int)0x412c << 16) | ((int)67 << 8) | ((int)0 << 7) | 81),
   (((int)0x37d8 << 16) | ((int)68 << 8) | ((int)0 << 7) | 82),
   (((int)0x2fe8 << 16) | ((int)69 << 8) | ((int)0 << 7) | 83),
   (((int)0x293c << 16) | ((int)70 << 8) | ((int)0 << 7) | 84),
   (((int)0x2379 << 16) | ((int)71 << 8) | ((int)0 << 7) | 86),
   (((int)0x1edf << 16) | ((int)72 << 8) | ((int)0 << 7) | 87),
   (((int)0x1aa9 << 16) | ((int)73 << 8) | ((int)0 << 7) | 87),
   (((int)0x174e << 16) | ((int)74 << 8) | ((int)0 << 7) | 72),
   (((int)0x1424 << 16) | ((int)75 << 8) | ((int)0 << 7) | 72),
   (((int)0x119c << 16) | ((int)76 << 8) | ((int)0 << 7) | 74),
   (((int)0x0f6b << 16) | ((int)77 << 8) | ((int)0 << 7) | 74),
   (((int)0x0d51 << 16) | ((int)78 << 8) | ((int)0 << 7) | 75),
   (((int)0x0bb6 << 16) | ((int)79 << 8) | ((int)0 << 7) | 77),
   (((int)0x0a40 << 16) | ((int)48 << 8) | ((int)0 << 7) | 77),
   (((int)0x5832 << 16) | ((int)81 << 8) | ((int)1 << 7) | 80),
   (((int)0x4d1c << 16) | ((int)82 << 8) | ((int)0 << 7) | 88),
   (((int)0x438e << 16) | ((int)83 << 8) | ((int)0 << 7) | 89),
   (((int)0x3bdd << 16) | ((int)84 << 8) | ((int)0 << 7) | 90),
   (((int)0x34ee << 16) | ((int)85 << 8) | ((int)0 << 7) | 91),
   (((int)0x2eae << 16) | ((int)86 << 8) | ((int)0 << 7) | 92),
   (((int)0x299a << 16) | ((int)87 << 8) | ((int)0 << 7) | 93),
   (((int)0x2516 << 16) | ((int)71 << 8) | ((int)0 << 7) | 86),
   (((int)0x5570 << 16) | ((int)89 << 8) | ((int)1 << 7) | 88),
   (((int)0x4ca9 << 16) | ((int)90 << 8) | ((int)0 << 7) | 95),
   (((int)0x44d9 << 16) | ((int)91 << 8) | ((int)0 << 7) | 96),
   (((int)0x3e22 << 16) | ((int)92 << 8) | ((int)0 << 7) | 97),
   (((int)0x3824 << 16) | ((int)93 << 8) | ((int)0 << 7) | 99),
   (((int)0x32b4 << 16) | ((int)94 << 8) | ((int)0 << 7) | 99),
   (((int)0x2e17 << 16) | ((int)86 << 8) | ((int)0 << 7) | 93),
   (((int)0x56a8 << 16) | ((int)96 << 8) | ((int)1 << 7) | 95),
   (((int)0x4f46 << 16) | ((int)97 << 8) | ((int)0 << 7) | 101),
   (((int)0x47e5 << 16) | ((int)98 << 8) | ((int)0 << 7) | 102),
   (((int)0x41cf << 16) | ((int)99 << 8) | ((int)0 << 7) | 103),
   (((int)0x3c3d << 16) | ((int)100 << 8) | ((int)0 << 7) | 104),
   (((int)0x375e << 16) | ((int)93 << 8) | ((int)0 << 7) | 99),
   (((int)0x5231 << 16) | ((int)102 << 8) | ((int)0 << 7) | 105),
   (((int)0x4c0f << 16) | ((int)103 << 8) | ((int)0 << 7) | 106),
   (((int)0x4639 << 16) | ((int)104 << 8) | ((int)0 << 7) | 107),
   (((int)0x415e << 16) | ((int)99 << 8) | ((int)0 << 7) | 103),
   (((int)0x5627 << 16) | ((int)106 << 8) | ((int)1 << 7) | 105),
   (((int)0x50e7 << 16) | ((int)107 << 8) | ((int)0 << 7) | 108),
   (((int)0x4b85 << 16) | ((int)103 << 8) | ((int)0 << 7) | 109),
   (((int)0x5597 << 16) | ((int)109 << 8) | ((int)0 << 7) | 110),
   (((int)0x504f << 16) | ((int)107 << 8) | ((int)0 << 7) | 111),
   (((int)0x5a10 << 16) | ((int)111 << 8) | ((int)1 << 7) | 110),
   (((int)0x5522 << 16) | ((int)109 << 8) | ((int)0 << 7) | 112),
   (((int)0x59eb << 16) | ((int)111 << 8) | ((int)1 << 7) | 112)
};

// ---- arithmetic decoder (T.81 Annex D) --------------------------------------
// libjpeg's jdarith.c, with the byte fetch pulling from the coroutine.

int  ar_c, ar_a, ar_ct;
int  ar_last_dc[4];
int  ar_dc_context[4];
byte ar_dc_stats[16][64];
byte ar_ac_stats[16][256];
uint ar_dead;                 // set once the coder hits a bad code
int  ar_v;                    // (pjpg) the AC value ar_decode_ac_val decoded last

// The arithmetic coder's own byte fetch.  Same FF00 / marker rules as the
// Huffman bit reader; once a marker is seen it feeds zeroes, as libjpeg does.
uint ar_byte( void ) {
  uint c;
  if( e_marker || e_eof ) return 0;
  c = get();
  if( c==uint(-1) ) { e_eof=1; return 0; }
  e_bytes++;
  if( c!=0xFF ) return c;
  do {
    c = get();
    if( c==uint(-1) ) { e_eof=1; return 0; }
    e_bytes++;
  } while( c==0xFF );
  if( c==0 ) return 0xFF;
  e_marker = c;
  return 0;
}

int arith_decode( byte* st ) {
  int qe,temp,sv,data;
  byte nl,nm;
  while( ar_a < 0x8000 ) {
    if( --ar_ct < 0 ) {
      data = int( ar_byte() );
      ar_c = (ar_c<<8) | data;
      if( (ar_ct += 8) < 0 ) if( ++ar_ct == 0 ) ar_a = 0x8000;
    }
    ar_a <<= 1;
  }
  sv = *st;
  qe = jaritab[ sv & 0x7F ];
  nl = byte(qe & 0xFF); qe >>= 8;
  nm = byte(qe & 0xFF); qe >>= 8;
  temp = ar_a - qe;
  ar_a = temp;
  temp <<= ar_ct;
  if( ar_c >= temp ) {
    ar_c -= temp;
    if( ar_a < qe ) { ar_a = qe; *st = byte((sv & 0x80) ^ nm); }
    else            { ar_a = qe; *st = byte((sv & 0x80) ^ nl); sv ^= 0x80; }
  } else if( ar_a < 0x8000 ) {
    if( ar_a < qe ) { *st = byte((sv & 0x80) ^ nl); sv ^= 0x80; }
    else            { *st = byte((sv & 0x80) ^ nm); }
  }
  return sv >> 7;
}

void arith_reset_coder( void ) { ar_c=0; ar_a=0; ar_ct=-16; ar_dead=0; }

void arith_reset_stats( void ) {
  uint i;
  for( i=0; i<uint(comps_in_scan); i++ ) {
    uint c = cs_cmp[i];
    if( (progressive_mode==0) || ((Ss==0) && (Ah==0)) ) {
      bzero( ar_dc_stats[ comp_info[c].dc_tbl_no & 15 ] );
      ar_last_dc[i] = 0; ar_dc_context[i] = 0;
    }
    if( (progressive_mode==0) || Ss ) bzero( ar_ac_stats[ comp_info[c].ac_tbl_no & 15 ] );
  }
}

// libjpeg's decode_mcu1 (sequential) and decode_mcu1_DC_first share this
uint ar_decode_dc( uint ci, uint tbl ) {
  byte* st;
  int sign,v,m;
  st = ar_dc_stats[tbl] + ar_dc_context[ci];
  if( arith_decode(st)==0 ) { ar_dc_context[ci] = 0; return 1; }
  sign = arith_decode( st+1 );
  st += 2; st += sign;
  if( (m = arith_decode(st)) != 0 ) {
    st = ar_dc_stats[tbl] + 20;
    while( arith_decode(st) ) {
      if( (m <<= 1) == 0x8000 ) { ar_dead=1; return 0; }
      st += 1;
    }
  }
  if( m < ((1 << arith_dc_L[tbl]) >> 1) )      ar_dc_context[ci] = 0;
  else if( m > ((1 << arith_dc_U[tbl]) >> 1) ) ar_dc_context[ci] = 12 + (sign*4);
  else                                         ar_dc_context[ci] = 4 + (sign*4);
  v = m;
  st += 14;
  while( m >>= 1 ) if( arith_decode(st) ) v |= m;
  v += 1; if( sign ) v = -v;
  ar_last_dc[ci] += v;
  return 1;
}

// one AC coefficient magnitude, shared by the sequential and AC-first paths
uint ar_decode_ac_val( uint tbl, byte* st, int k ) {
  int sign,v,m;
  ar_ac_stats[tbl][245] = 0;
  sign = arith_decode( ar_ac_stats[tbl] + 245 );
  st += 2;
  if( (m = arith_decode(st)) != 0 ) {
    if( arith_decode(st) ) {
      m <<= 1;
      st = ar_ac_stats[tbl] + ( (k <= int(arith_ac_K[tbl])) ? 189 : 217 );
      while( arith_decode(st) ) {
        if( (m <<= 1) == 0x8000 ) { ar_dead=1; return 0; }
        st += 1;
      }
    }
  }
  v = m;
  st += 14;
  while( m >>= 1 ) if( arith_decode(st) ) v |= m;
  v += 1; ar_v = sign ? -v : v;
  return 1;
}

uint ar_mcu_seq( void ) {
  uint blkn,ci,tbl; int k; byte* st;
  if( ar_dead ) return 1;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    ci = uint(MCU_membership[blkn]);
    tbl = uint(comp_info[cs_cmp[ci]].dc_tbl_no) & 15;
    if( !ar_decode_dc(ci,tbl) ) return 1;
    tbl = uint(comp_info[cs_cmp[ci]].ac_tbl_no) & 15;
    for( k=1; k<64; k++ ) {
      st = ar_ac_stats[tbl] + 3*(k-1);
      if( arith_decode(st) ) break;
      while( arith_decode(st+1)==0 ) {
        st += 3; k++;
        if( k>=64 ) { ar_dead=1; return 1; }
      }
      if( !ar_decode_ac_val(tbl,st,k) ) return 1;
    }
    e_blocks++;
  }
  return 1;
}

uint ar_mcu_dc_first( void ) {
  uint blkn,ci,tbl;
  if( ar_dead ) return 1;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    ci = uint(MCU_membership[blkn]);
    tbl = uint(comp_info[cs_cmp[ci]].dc_tbl_no) & 15;
    if( !ar_decode_dc(ci,tbl) ) return 1;
    e_blocks++;
  }
  return 1;
}

uint ar_mcu_dc_refine( void ) {
  uint blkn; byte st[4];
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    st[0] = 0;
    (void)arith_decode( st );
    e_blocks++;
  }
  return 1;
}

uint ar_mcu_ac_first( void ) {
  uint tbl; int k; byte* st;
  if( ar_dead ) { e_blocks++; return 1; }
  tbl = uint(comp_info[cs_cmp[0]].ac_tbl_no) & 15;
  nz_load();
  for( k=int(Ss); k<=int(Se); k++ ) {
    st = ar_ac_stats[tbl] + 3*(k-1);
    if( arith_decode(st) ) break;
    while( arith_decode(st+1)==0 ) {
      st += 3; k++;
      if( k > int(Se) ) { ar_dead=1; nz_store(); e_blocks++; return 1; }
    }
    if( !ar_decode_ac_val(tbl,st,k) ) { nz_store(); e_blocks++; return 1; }
    if( (k>=0) && (k<64) ) nz_cur |= qword(1)<<k;
  }
  nz_store(); e_blocks++;
  return 1;
}

uint ar_mcu_ac_refine( void ) {
  uint tbl; int k,kex; byte* st;
  if( ar_dead ) { e_blocks++; return 1; }
  tbl = uint(comp_info[cs_cmp[0]].ac_tbl_no) & 15;
  nz_load();
  // libjpeg scans down for the highest nonzero coefficient; the bitmap has it
  for( kex=int(Se)+1; kex>1; kex-- ) if( (nz_cur>>(kex-1)) & 1 ) break;
  for( k=int(Ss); k<=int(Se); k++ ) {
    st = ar_ac_stats[tbl] + 3*(k-1);
    if( k>=kex ) if( arith_decode(st) ) break;
    while(1) {
      if( (nz_cur>>k) & 1 ) {
        (void)arith_decode( st+2 );          // correction bit
        break;
      }
      if( arith_decode(st+1) ) {
        ar_ac_stats[tbl][245] = 0;
        (void)arith_decode( ar_ac_stats[tbl] + 245 );   // sign
        nz_cur |= qword(1)<<k;                          // newly nonzero
        break;
      }
      st += 3; k++;
      if( k > int(Se) ) { ar_dead=1; nz_store(); e_blocks++; return 1; }
    }
  }
  nz_store(); e_blocks++;
  return 1;
}

// ---- per-scan setup ---------------------------------------------------------
// libjpeg's per_scan_setup, filling the MCU geometry pjpg's cinfo already has
// fields for.

uint per_scan_setup( void ) {
  uint ci,mcublks;
  if( comps_in_scan==1 ) {
    jpeg_component_info& c = *cur_comp_info[0];
    MCUs_per_row = c.width_in_blocks;
    MCU_rows_in_scan = c.height_in_blocks;
    c.MCU_width = 1; c.MCU_height = 1; c.MCU_blocks = 1;
    blocks_in_MCU = 1;
    MCU_membership[0] = 0;
  } else {
    if( (comps_in_scan<=0) || (comps_in_scan>4) ) return 0;
    MCUs_per_row     = jdiv_round_up( int(image_width),  max_h_samp_factor*du_side() );
    MCU_rows_in_scan = jdiv_round_up( int(image_height), max_v_samp_factor*du_side() );
    blocks_in_MCU = 0;
    for( ci=0; ci<uint(comps_in_scan); ci++ ) {
      jpeg_component_info& c = *cur_comp_info[ci];
      c.MCU_width = c.h_samp_factor;
      c.MCU_height = c.v_samp_factor;
      c.MCU_blocks = c.MCU_width * c.MCU_height;
      mcublks = uint(c.MCU_blocks);
      if( uint(blocks_in_MCU)+mcublks > 10 ) return 0;   // sampling factors too large
      while( mcublks-- > 0 ) MCU_membership[blocks_in_MCU++] = int(ci);
    }
  }
  if( (MCUs_per_row==0) || (MCU_rows_in_scan==0) ) return 0;
  return 1;
}

// (pjpg) the side of a data unit: an 8x8 block, a lossless frame's sample
int du_side( void ) { return sof_lossless ? 1 : 8; }

// Block geometry for the frame, libjpeg's initial_setup.  Called once per SOF.
uint setup_frame_blocks( void ) {
  uint c;
  if( (image_width==0) || (image_height==0) ) return 0;
  if( (max_h_samp_factor<1) || (max_v_samp_factor<1) ) return 0;
  for( c=0; c<uint(num_components); c++ ) {
    comp_info[c].width_in_blocks  =
      uint(jdiv_round_up( int(image_width) *comp_info[c].h_samp_factor, max_h_samp_factor*du_side() ));
    comp_info[c].height_in_blocks =
      uint(jdiv_round_up( int(image_height)*comp_info[c].v_samp_factor, max_v_samp_factor*du_side() ));
    comp_info[c].blocks_total = comp_info[c].width_in_blocks * comp_info[c].height_in_blocks;
    if( comp_info[c].blocks_total==0 ) return 0;
  }
  return 1;
}

// ---- restart ----------------------------------------------------------------

// Advance to the next marker in the input, whatever it is.  Used to find the
// RSTn between restart intervals and the marker that ends the scan.
uint e_resync;      // bytes next_marker_now() had to skip to find the marker

uint next_marker_now( void ) {
  uint c;
  if( e_marker ) return e_marker;
  while(1) {
    c = get();
    if( c==uint(-1) ) { e_eof=1; return 0; }
    e_bytes++;
    if( c!=0xFF ) { e_resync++; continue; }
    do {
      c = get();
      if( c==uint(-1) ) { e_eof=1; return 0; }
      e_bytes++;
    } while( c==0xFF );
    if( c==0 ) { e_resync += 2; continue; }   // stuffed byte, still entropy data
    e_marker = c;
    return c;
  }
}

// libjpeg's process_restart: drop the pad bits, consume the RSTn, reset the
// predictors.  0 if what follows is not a restart marker, which ends the scan.
uint process_restart( void ) {
  uint i,m;
  if( f_capture && !arith_code ) cap_pad();
  e_bits = 0; e_buf = 0;
  m = next_marker_now();
  if( (m==0) || ((m & 0xF8) != M_RST0) ) return 0;
  e_marker = 0;                          // consumed; entropy data resumes
  n_rst_seen++;
  for( i=0; i<4; i++ ) last_dc_val[i] = 0;
  EOBRUN = 0;
  e_short = 0;
  restarts_to_go = restart_interval;
  if( arith_code ) { arith_reset_stats(); arith_reset_coder(); }
  return 1;
}

// ---- the scan driver --------------------------------------------------------

uint e_scan_ok;        // 1 if the last scan decoded without complaint
uint n_scan_dec;       // scans actually decoded
uint n_scan_bad;       // scans that should have decoded and did not, whether
                       // they failed in the data or never got as far as it.
                       // e_scan_ok only describes the last scan, and a detector
                       // deciding whether a candidate really is a JPEG needs
                       // the whole image's verdict, not the final scan's.

// libjpeg's scan-parameter validation (jdphuff.c start_pass_phuff_decoder and
// jdhuff.c start_pass_huff_decoder).  These are exact rules, not heuristics: a
// scan that breaks them cannot be decoded by any conforming decoder.
uint scan_params_valid( void ) {
  uint bad = 0;
  if( progressive_mode ) {
    if( Ss==0 ) {
      if( Se!=0 ) bad = 1;                      // a DC scan covers only coef 0
    } else {
      if( (Ss>Se) || (Se>=64) ) bad = 1;
      if( comps_in_scan!=1 ) bad = 1;           // an AC scan is single-component
    }
    if( Ah!=0 ) { if( Al != Ah-1 ) bad = 1; }   // refinement must be Al = Ah-1
    if( Al>13 ) bad = 1;
  } else {
    if( (Ss!=0) || (Se!=63) ) bad = 1;
    if( (Ah!=0) || (Al!=0) ) bad = 1;
  }
  if( bad ) {
    pjpg_err( E_BADSOS, progressive_mode ? "invalid progressive scan parameters"
                                         : "invalid sequential scan parameters" );
    return 0;
  }
  return 1;
}

// Can this scan be entropy-decoded at all?
uint scan_decodable( void ) {
  uint i,c;
  if( saw_SOF==0 ) return 0;
  if( !setup_frame_blocks() ) return 0;
  if( sof_hier || sof_diff ) return 0;
  if( f_SOS==0 ) return 0;
  if( (comps_in_scan<1) || (comps_in_scan>4) ) return 0;
  if( sof_ls ) {
    // (pjpg) a JPEG-LS scan (jls.inc): lossless or near-lossless (NEAR,
    // the Ss, checked by jl_params()), no point transform, restart
    // intervals of lines (version 73), a mapping table or none (version
    // 76: its samples the table's indices, coded as samples are, the
    // table an LSE's in the header); interleave mode 0 of one component,
    // 1 or 2 of more; every component a sample per pixel; the parameters
    // T.87's
    if( arith_code || (Se>2) || Ah || Al ) return 0;
    if( (comps_in_scan>1) != (Se!=0) ) return 0;
    if( (max_h_samp_factor!=1) || (max_v_samp_factor!=1) ) return 0;
    if( !jl_params() ) return 0;
  } else if( sof_lossless ) {
    // (pjpg) a lossless scan, Huffman-coded: predictor 1..7, a point
    // transform below the precision (an interleaved one's MCU holds each
    // component's H x V samples, as Canon's sRAW has them)
    if( arith_code || (Ss<1) || (Ss>7) || Se || Ah || (int(Al)>=data_precision) ) return 0;
  } else {
    if( !scan_params_valid() ) return 0;
    if( (data_precision!=8) && (data_precision!=12) ) return 0;  // (pjpg: 12-bit too, M8)
    if( Se>63 ) return 0;
  }
  for( i=0; i<uint(comps_in_scan); i++ ) {
    if( cur_comp_info[i]==0 ) return 0;          // header never resolved it
    c = cs_cmp[i];
    if( c>=uint(num_components) ) return 0;
    if( (comp_info[c].h_samp_factor<1) || (comp_info[c].v_samp_factor<1) ) return 0;
  }
  return 1;
}

// Build the Huffman tables this scan needs.  0 if one was never defined.
uint scan_tables_ready( void ) {
  uint i,c;
  if( arith_code || sof_ls ) return 1;
  for( i=0; i<uint(comps_in_scan); i++ ) {
    c = cs_cmp[i];
    if( sof_lossless ) { if( !make_derived(1,uint(comp_info[c].dc_tbl_no)) ) return 0; continue; }
    if( progressive_mode ) {
      if( Ss==0 ) { if( Ah==0 ) if( !make_derived(1,uint(comp_info[c].dc_tbl_no)) ) return 0; }
      else        { if( !make_derived(0,uint(comp_info[c].ac_tbl_no)) ) return 0; }
    } else {
      if( !make_derived(1,uint(comp_info[c].dc_tbl_no)) ) return 0;
      if( !make_derived(0,uint(comp_info[c].ac_tbl_no)) ) return 0;
    }
  }
  return 1;
}

// Point the per-MCU-block table pointers at the right derived tables.
void scan_bind_tables( void ) {
  uint blkn,ci,c;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    ci = uint(MCU_membership[blkn]);
    c = cs_cmp[ci];
    dc_cur[blkn] = &dtbl[0][ uint(comp_info[c].dc_tbl_no) & 3 ];
    ac_cur[blkn] = &dtbl[1][ uint(comp_info[c].ac_tbl_no) & 3 ];
  }
}

// (pjpg) the gap gp[gp_i], from MCU m: its data to the marker that ends it,
// unread (the bits and bytes already fetched its too); 0 if the input ends
// first
// (pjpg, compressing) is the SOI marker just read the damage's data: no
// FF after it, as there is after an image's SOI?
uint soi_stray( void ) { return t_src && (at()<t_len) && (t_src[at()]!=0xFF); }
uint gap_skip( uint m ) {
  pj_gap& g = gp[gp_i];
  g.log = slog_n;
  uint mcus = MCUs_per_row * MCU_rows_in_scan, ri = uint(restart_interval), c, d, iv;
  iv = ri ? m / ri : 0;
  e_bits = 0; e_buf = 0; e_short = 0;
  for(;;) {
    c = next_marker_now();
    if( c==0 ) return 0;
    if( (c & 0xF8)==M_RST0 ) {
      if( ri ) {
        d = (c - M_RST0 - iv) & 7;            // the intervals after the gap's first it covers
        if( qword(iv+d+1)*ri < mcus ) { g.mr = (iv+d+1)*ri; break; }
      }
    } else if( (c>=0xC0) && !((c==M_SOI) && soi_stray()) ) { g.mr = mcus; break; }
    e_marker = 0;                           // damage's: data
  }
  g.end = at() - 2;
  g.got = 1;
  return 1;
}

// (pjpg) Resynchronising gaps (version 23). In a Huffman-coded scan without
// restart markers whose MCUs are DC and AC (sequential), DC alone (a
// progressive DC first scan) or one block's band (a progressive AC first
// scan; an end-of-band run covers its blocks), a gap may end where the data
// is whole again rather than at the scan's end. The compressor's search
// (rs_find(), rs 2) takes each bit from the next unread byte on, in order,
// as an MCU's start and decodes from there (with the scan's tables, into
// nothing: rs_mcu())
// to the marker that ends the scan; the first from which every MCU decodes
// and fewer than 8 bits are left after the last, with fewer MCUs than are
// left after the gap's first, is where the gap ends (end its byte, rb the
// bits of it before; mr the scan's MCUs less those decoded). Huffman codes
// resynchronise: a path soon reaches an MCU start that one tried before
// reached, whose outcome the memo keeps (rs_hk, rs_hv), so each MCU start
// is decoded from once. The capture (gap_resync(), rs 1) skips the bytes
// to end, takes that byte's bits after the first rb, and resumes at MCU mr
// with the DC predictions 0 and no end-of-band run, as after a restart; the
// writer so.
enum { RS_WINDOW = 1u<<23 };   // bits tried as a gap's end, at most
const byte* t_src;          // compressing: the candidate's bytes read so far (0: none), how many
qword t_len;
byte* rs_d;                 // the scan's data from the next unread byte to its marker, destuffed
uint  rs_n, rs_dcap;
uint* rs_st;                // each stuffed FF's index in rs_d, and the raw bytes before it
uint* rs_sx;                //   more than rs_d's (its 00 and fill bytes; summed)
uint  rs_sp;                // rs_d's bytes up to the last marker in the damage, taken as data
uint  rs_ns, rs_scap, rs_xcap;
qword* rs_hk;               // the memo: an MCU start (its bit + 1; a refinement scan's, its
uint* rs_hv;                //   block << 32 too) and the MCUs decoded from it to the scan's
                            //   end (RS_DEAD: not to the end; a refinement scan's 0: to it)
uint  rs_hcap, rs_hn;
uint* rs_pl;                // a path's MCU starts
uint  rs_pcap;
qword rs_tb;                // the trial reader: its bits, how many, the next byte of rs_d
int   rs_tn;
uint  rs_tp;
enum { RS_DEAD = ~0u };

void rs_free( void ) {
  free( rs_d ); free( rs_st ); free( rs_sx ); free( rs_hk ); free( rs_hv ); free( rs_pl );
  rs_d = 0; rs_hk = 0; rs_st = rs_sx = rs_hv = rs_pl = 0;
  rs_n = rs_dcap = rs_ns = rs_scap = rs_xcap = rs_hcap = rs_hn = rs_pcap = 0;
}
// room for n elements of size z in *p (holding cap): 0 if none
uint rs_room( void** p, uint& cap, uint n, uint z ) {
  if( n<=cap ) return 1;
  uint c = cap ? cap : 4096;
  while( c<n ) { if( c>(1u<<29) ) return 0; c *= 2; }
  void* q = realloc( *p, size_t(c)*z );
  if( !q ) return 0;
  *p = q; cap = c;
  return 1;
}
// the scan's data from t_src[a] to the marker that ends it, destuffed into
// rs_d: 0 if the input ends first (or it is too long). A marker that cannot
// end a scan without restart markers (below C0, a restart marker, an SOI
// with no FF after it) is the damage's data: its FF and its byte go in as
// data, and no path may start before them (rs_sp)
uint rs_destuff( qword a ) {
  qword i = a, j;
  uint x = 0;
  rs_n = 0; rs_ns = 0; rs_sp = 0;
  while( i<t_len ) {
    byte c = t_src[i];
    if( rs_n>=(1u<<28) || !rs_room( (void**)&rs_d, rs_dcap, rs_n+1, 1 ) ) return 0;
    if( c==0xFF ) {
      for( j=i+1; j<t_len && t_src[j]==0xFF; j++ ) ;
      if( j>=t_len ) return 0;
      if( t_src[j]!=0 ) {
        const byte mk = t_src[j];
        if( (mk>=0xC0) && ((mk&0xF8)!=M_RST0) && !((mk==M_SOI) && (j+1<t_len) && (t_src[j+1]!=0xFF)) ) return 1;   // the marker
        if( j-i>1 ) {                       // (its fill bytes)
          if( !rs_room( (void**)&rs_st, rs_scap, rs_ns+1, 4 ) ) return 0;
          if( !rs_room( (void**)&rs_sx, rs_xcap, rs_ns+1, 4 ) ) return 0;
          x += uint(j-i-1);
          rs_st[rs_ns] = rs_n; rs_sx[rs_ns] = x; rs_ns++;
        }
        rs_d[rs_n++] = 0xFF;
        rs_sp = rs_n+1;
        i = j;
        continue;
      }
      if( !rs_room( (void**)&rs_st, rs_scap, rs_ns+1, 4 ) ) return 0;
      if( !rs_room( (void**)&rs_sx, rs_xcap, rs_ns+1, 4 ) ) return 0;
      x += uint(j-i);
      rs_st[rs_ns] = rs_n; rs_sx[rs_ns] = x; rs_ns++;
      rs_d[rs_n++] = 0xFF;
      i = j+1;
      continue;
    }
    rs_d[rs_n++] = c;
    i++;
  }
  return 0;
}
// the raw index (from t_src[a]) of rs_d[j]
qword rs_raw( qword a, uint j ) {
  uint lo = 0, hi = rs_ns;             // (the stuffed FFs before j: rs_st[0..lo))
  while( lo<hi ) { uint md = (lo+hi)/2; if( rs_st[md]<j ) lo = md+1; else hi = md; }
  return a + j + (lo ? rs_sx[lo-1] : 0);
}
// the first bit of rs_d (from t_src[a]) at or after raw byte r
uint rs_from( qword a, qword r ) {
  uint lo = 0, hi = rs_n;
  if( r<=a ) return 0;
  while( lo<hi ) { uint md = (lo+hi)/2; if( rs_raw( a, md )<r ) lo = md+1; else hi = md; }
  return lo*8;
}
void rs_fill( void ) { while( rs_tn<=56 && rs_tp<rs_n ) { rs_tb = (rs_tb<<8) | rs_d[rs_tp++]; rs_tn += 8; } }
void rs_seek( uint p ) { rs_tp = p>>3; rs_tn = 0; rs_tb = 0; rs_fill(); rs_tn -= int(p&7); }
uint rs_pos( void ) { return rs_tp*8 - uint(rs_tn); }
uint rs_skip( int n ) {
  if( rs_tn<n ) { rs_fill(); if( rs_tn<n ) return 0; }
  rs_tn -= n;
  return 1;
}
// a symbol: -1 if no code of the table (or the data ends first)
int rs_huff( const d_tbl& t ) {
  int code = 0, l;
  if( rs_tn<16 ) rs_fill();
  if( rs_tn>=HUFF_LOOKAHEAD ) {
    uint look = uint( rs_tb >> (rs_tn-HUFF_LOOKAHEAD) ) & ((1u<<HUFF_LOOKAHEAD)-1);
    int nb = t.look_nbits[look];
    if( nb ) { rs_tn -= nb; return t.look_sym[look]; }
  }
  for( l=1; l<=16; l++ ) {
    if( rs_tn<1 ) return -1;
    rs_tn--;
    code = (code<<1) | int( (rs_tb>>rs_tn) & 1 );
    if( code<=t.maxcode[l] ) return t.pub->huffval[ (code + t.valoffset[l]) & 255 ];
  }
  return -1;
}
// one MCU from the trial reader, into nothing: the MCUs it covers (1, or
// in an AC first scan an end-of-band run's blocks), 0 if it does not decode
// (no code, a run past the band's end, the data's end first)
uint rs_mcu( void ) {
  uint blkn,e;
  int  s,k,r,z;
  if( progressive_mode && Ss ) {         // (an AC first scan: one block)
    z = 0;
    for( k=int(Ss); k<=int(Se); k++ ) {
      s = rs_huff( *ac_cur[0] );
      if( s<0 ) return 0;
      r = s>>4; s &= 15;
      if( s ) { k += r; if( (k>int(Se)) || !rs_skip(s) ) return 0; z = 0; }
      else if( r==15 ) { k += 15; if( k>=int(Se) ) return 0; z = 1; }
      else {
        if( z ) return 0;                  // (an encoder writes a ZRL only before a value)
        e = 1u<<r;
        if( r ) { if( rs_tn<r ) rs_fill(); if( rs_tn<r ) return 0; rs_tn -= r; e += uint( (rs_tb>>rs_tn) & ((1u<<r)-1) ); }
        return e;
      }
    }
    return 1;
  }
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    s = rs_huff( *dc_cur[blkn] );
    if( (s<0) || (s>15) || (s && !rs_skip(s)) ) return 0;
    if( progressive_mode ) continue;
    for( z=0, k=1; k<64; k++ ) {
      s = rs_huff( *ac_cur[blkn] );
      if( s<0 ) return 0;
      r = s>>4; s &= 15;
      if( s ) { k += r; if( (k>63) || !rs_skip(s) ) return 0; z = 0; }
      else { if( r!=15 ) { if( z && (e_zr&1) ) return 0; break; } k += 15; if( k>63 || (k==63 && (e_zr&1)) ) return 0; z = 1; }   // (a ZRL a coefficient follows, unless the scan's blocks so far end otherwise)
    }
  }
  return 1;
}
// (a sequential scan) one MCU from the trial reader as rs_mcu(), each
// block's coefficients 1 to 63 summed in magnitude in rs_e: 0 if it does
// not decode
uint rs_e[10];
uint rs_mcu_e( void ) {
  uint blkn, v;
  int  s,k,r,z;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    rs_e[blkn] = 0;
    s = rs_huff( *dc_cur[blkn] );
    if( (s<0) || (s>15) || (s && !rs_skip(s)) ) return 0;
    for( z=0, k=1; k<64; k++ ) {
      s = rs_huff( *ac_cur[blkn] );
      if( s<0 ) return 0;
      r = s>>4; s &= 15;
      if( s ) {
        k += r;
        if( k>63 ) return 0;
        if( rs_tn<s ) rs_fill();
        if( rs_tn<s ) return 0;
        rs_tn -= s;
        v = uint( (rs_tb>>rs_tn) & ((1u<<s)-1) );
        rs_e[blkn] += v>>(s-1) ? v : (1u<<s)-1-v;
        z = 0;
      }
      else { if( r!=15 ) { if( z && (e_zr&1) ) return 0; break; } k += 15; if( k>63 || (k==63 && (e_zr&1)) ) return 0; z = 1; }
    }
  }
  return 1;
}
// the coefficients kl to kh (in zigzag order) of block b summed in
// magnitude, >> Al
uint rs_band( const short* b, int kl, int kh ) {
  uint e = 0;
  for( int k=kl; k<=kh; k++ ) e += uint( abs( int(b[jpeg_natural_order[k]]) ) );
  return e>>Al;
}
// whether block (x, y) of component c, its coefficients kl to kh summing
// e (rs_band()), looks decoded from damage: e at least RS_GMUL times the
// most of the three blocks an MCU row above (vs block rows: x - 1, x, x +
// 1, in the planes) and RS_GMIN more (an undamaged image's blocks 1 to 4 %
// so, a damaged one's garbage most)
uint rs_gblk( uint c, uint x, uint y, uint vs, uint e, int kl, int kh ) {
  uint u = 0, v;
  if( (y<vs) || (x>=cpw[c]) || (y-vs>=cph[c]) ) return 0;
  const short* r = cpl[c] + size_t(y-vs)*cpw[c]*64;
  for( uint xx = x ? x-1 : 0; (xx<=x+1) && (xx<cpw[c]); xx++ ) { v = rs_band( r + size_t(xx)*64, kl, kh ); if( v>u ) u = v; }
  return e >= RS_GMUL*u + RS_GMIN;
}
// (a sequential scan) whether MCU j whose blocks' sums rs_e holds looks
// decoded from damage: one of its blocks does (rs_gblk())
uint rs_garbage( uint j ) {
  const uint R = MCUs_per_row;
  uint blkn, c, x, y, vs;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    c = cap_c[blkn];
    vs = comps_in_scan==1 ? 1 : uint(comp_info[c].v_samp_factor);
    y = comps_in_scan==1 ? j/R : (j/R)*vs + cap_by[blkn];
    x = comps_in_scan==1 ? j%R : (j%R)*uint(comp_info[c].h_samp_factor) + cap_bx[blkn];
    if( rs_gblk( c, x, y, vs, rs_e[blkn], 1, 63 ) ) return 1;
  }
  return 0;
}
// the memo: key a bit + 1 (and a block << 32)
static uint rs_hash( qword key ) { return uint( (key*0x9E3779B97F4A7C15ull) >> 32 ); }
uint rs_hget( qword key, uint& v ) {
  if( !rs_hcap ) return 0;
  uint i = rs_hash(key) & (rs_hcap-1);
  while( rs_hk[i] ) { if( rs_hk[i]==key ) { v = rs_hv[i]; return 1; } i = (i+1) & (rs_hcap-1); }
  return 0;
}
uint rs_hput( qword key, uint v ) {
  uint i;
  if( 2*(rs_hn+1) > rs_hcap ) {      // (grown, the entries again)
    uint oc = rs_hcap, nc = oc ? 2*oc : 1u<<16;
    if( nc>(1u<<28) ) return 0;
    qword* nk = (qword*)calloc( nc, 8 );
    uint* nv = (uint*)calloc( nc, 4 );
    if( !nk || !nv ) { free( nk ); free( nv ); return 0; }
    for( i=0; i<oc; i++ ) if( rs_hk[i] ) {
      uint j = rs_hash(rs_hk[i]) & (nc-1);
      while( nk[j] ) j = (j+1) & (nc-1);
      nk[j] = rs_hk[i]; nv[j] = rs_hv[i];
    }
    free( rs_hk ); free( rs_hv );
    rs_hk = nk; rs_hv = nv; rs_hcap = nc;
  }
  i = rs_hash(key) & (rs_hcap-1);
  while( rs_hk[i] && rs_hk[i]!=key ) i = (i+1) & (rs_hcap-1);
  if( !rs_hk[i] ) rs_hn++;
  rs_hk[i] = key; rs_hv[i] = v;
  return 1;
}
// a progressive AC refinement scan's block b (version 24) from the trial
// reader, into nothing, e its end-of-band run before and after: its band's
// history the planes' (what the scans before gave it); 0 if it does not
// decode (no code, a value other than 1, a run past the band's end)
uint rs_ref_blk( uint b, uint& e ) {
  const uint c = cs_cmp[0], row = b / MCUs_per_row, col = b % MCUs_per_row;
  const short* t = ((col<cpw[c]) && (row<cph[c])) ? cpl[c] + (size_t(row)*cpw[c]+col)*64 : 0;
  int s,k,r,z = 0;
  k = int(Ss);
  if( e==0 ) {
    for( ; k<=int(Se); k++ ) {
      s = rs_huff( *ac_cur[0] );
      if( s<0 ) return 0;
      r = s>>4; s &= 15;
      if( s ) { if( (s!=1) || !rs_skip(1) ) return 0; z = 0; }
      else if( r==15 ) z = 1;
      else {
        if( z ) return 0;                  // (an encoder writes a ZRL only before a value)
        e = 1u<<r;
        if( r ) { if( rs_tn<r ) rs_fill(); if( rs_tn<r ) return 0; rs_tn -= r; e += uint( (rs_tb>>rs_tn) & ((1u<<r)-1) ); }
        break;
      }
      for(;;) {                          // (the zeros the run skips, to the value's or the ZRL's end)
        if( k>int(Se) ) return 0;
        if( t && t[ jpeg_natural_order[k] ] ) { if( !rs_skip(1) ) return 0; }
        else if( --r<0 ) break;
        k++;
      }
    }
  }
  if( e>0 ) {
    for( ; k<=int(Se); k++ ) if( t && t[ jpeg_natural_order[k] ] && !rs_skip(1) ) return 0;
    e--;
  }
  return 1;
}
// (compressing, version 24) the gap gp[gp_i] of a progressive AC refinement
// scan, at block m: where it can end, at a block from its lo to its hi (the
// blocks its data may resume at: the end of the blocks whose history a gap
// before broke, or those after the scan's own damage), before the scan's
// next gap. Each bit from the next unread byte on, in order, with each such
// block, is decoded from (the block's history known, the block it resumes
// at is too) to that gap, or to the scan's end with fewer than 8 bits left
// and no end-of-band run; the memo keeps each (bit, block) start's outcome
// where no run is open. 1 if found (its end, rb and mr)
uint rs_find_ref( uint m ) {
  pj_gap& g = gp[gp_i];
  const uint mcus = MCUs_per_row * MCU_rows_in_scan;
  uint stop = ((gp_i+1<n_gp) && (gp[gp_i+1].k==g.k) && (gp[gp_i+1].ms<mcus)) ? gp[gp_i+1].ms : mcus;
  const qword a = at();
  if( cs_cmp[0]<4 )                    // (or at a gap of an earlier scan of the component, its band's: the history broken there)
    for( uint j=0; j<e_gbn[cs_cmp[0]]; j++ ) {
      const pj_gbrk& h = e_gb[cs_cmp[0]][j];
      if( (h.k<g.k) && (h.ms>m) && (h.ms<stop) && (h.ss<=Se) && (h.se>=Ss) ) stop = h.ms;
    }
  uint p, nb, lim, n, pos, b, b0, e, v, i, res, lo, hi, found = 0;
  qword work = 0, wmax;
  if( comps_in_scan!=1 || blocks_in_MCU!=1 || (a>=t_len) ) return 0;
  lo = g.lo>m+1 ? g.lo : m+1;
  hi = g.hi>lo ? g.hi : lo;
  if( hi+1>stop ) hi = stop-1;
  if( (stop==0) || (lo>hi) ) return 0;
  if( !rs_destuff( a ) || !rs_n ) { rs_free(); return 0; }
  nb = rs_n*8;
  p = rs_from( a, g.pmin );
  if( p<rs_sp*8 ) p = rs_sp*8;
  lim = nb-p<RS_WINDOW ? nb : p+RS_WINDOW;
  wmax = qword(mcus)*8 + (1u<<22);
  for( ; p<lim && !found; p++ )
    for( b0=lo; b0<=hi && !found; b0++ ) {
      n = 0; pos = p; b = b0; e = 0;
      rs_seek( p );
      for(;;) {
        if( b==stop ) { res = ((stop<mcus) || ((e==0) && (nb-pos<8))) ? 0 : RS_DEAD; break; }
        if( e==0 ) {
          if( rs_hget( (qword(b)<<32) | (pos+1), v ) ) { res = v; break; }
          if( !rs_room( (void**)&rs_pl, rs_pcap, 2*n+2, 4 ) ) { rs_free(); return 0; }
          rs_pl[2*n] = pos; rs_pl[2*n+1] = b; n++;
        }
        if( ++work>wmax ) { rs_free(); return 0; }
        if( !rs_ref_blk( b, e ) ) { res = RS_DEAD; break; }
        pos = rs_pos(); b++;
      }
      for( i=0; i<n; i++ )
        if( !rs_hput( (qword(rs_pl[2*i+1])<<32) | (rs_pl[2*i]+1), res ) ) { rs_free(); return 0; }
      if( res==0 ) { g.end = rs_raw( a, p>>3 ); g.rb = p&7; g.mr = b0; found = 1; }
    }
  rs_free();
  return found;
}
// the path from p: its MCU starts and the MCUs each covers, decoded, to
// one the memo has, or to where it fails (fewer than 8 bits left: the
// scan's end, rem 0); the memo then the MCUs from each start, RS_ODD set
// where the bits left after the last are not all 1s (a block's code, not
// padding). The MCUs from p and that flag, RS_DEAD if not to the end, or
// RS_FAIL (out of memory or work)
enum { RS_ODD = 1u<<31, RS_FAIL = ~1u };
uint rs_path( uint p, uint mcus, qword& work, qword wmax ) {
  const uint nb = rs_n*8;
  uint n = 0, pos = p, rem = RS_DEAD, v, c, i;
  rs_seek( p );
  for(;;) {
    if( rs_hget( pos+1, v ) ) { rem = v; break; }
    if( ++work>wmax || !rs_room( (void**)&rs_pl, rs_pcap, 2*n+2, 4 ) ) return RS_FAIL;
    c = rs_mcu();
    if( !c ) {
      if( nb-pos<8 ) {
        uint k = nb-pos, mk = (1u<<k)-1;
        rem = ( k && ((rs_d[rs_n-1] & mk)!=mk) ) ? RS_ODD : 0;
      }
      if( !rs_hput( pos+1, rem ) ) return RS_FAIL;
      break;
    }
    rs_pl[2*n] = pos; rs_pl[2*n+1] = c < mcus ? c : mcus; n++;
    pos = rs_pos();
  }
  for( i=n; i-->0; ) {
    if( rem!=RS_DEAD ) { rem += rs_pl[2*i+1]; if( (rem&~RS_ODD)>mcus ) rem = RS_DEAD; }
    if( !rs_hput( rs_pl[2*i]+1, rem ) ) return RS_FAIL;
  }
  return rem;
}
// (compressing) the gap gp[gp_i], at MCU m of this scan: where it can end
// (its end, rb and mr), 1 if found. The first start found may be out of
// step with the blocks of each MCU where its tables repeat (four
// components with one table pair: its MCUs each the last block of one and
// the first three of the next), its data then ending with a block's code
// (fewer than 8 bits: a CMYK image's flat K block) rather than padding;
// a start from there to its first MCU's end whose data ends in padding (1
// bits, or none) is taken instead, if any. That start may be in the damage
// still, its first MCUs garbage before its path meets the data's own MCU
// starts: in a sequential scan the gap ends past those that look it
// (rs_garbage(): at most RS_GBACK, each with the MCU a row above decoded)
uint rs_find( uint m ) {
  pj_gap& g = gp[gp_i];
  const uint mcus = MCUs_per_row * MCU_rows_in_scan;
  qword a = at();
  uint p, nb, lim, rem, p0 = 0, r0 = 0, found = 0;
  qword work = 0, wmax;
  if( !t_src || e_marker || e_eof || restart_interval || arith_code || sof_lossless || sof_ls ) return 0;
  if( Ah ) return Ss && progressive_mode ? rs_find_ref( m ) : 0;
  if( (Ss && !progressive_mode) || (m+2>mcus) || (mcus>=(1u<<30)) || (a>=t_len) ) return 0;
  uint kb = 0;
  if( g.fl>m ) {                       // (a floor: from the decoder's next bit, its buffered bits' bytes before at())
    uint k = uint(e_bits+7)>>3, q;
    for( q=0; q<k; q++ ) {
      if( !a ) return 0;
      if( (a>=2) && (t_src[a-1]==0) && (t_src[a-2]==0xFF) ) { a -= 2; while( a && (t_src[a-1]==0xFF) ) a--; }
      else a--;
    }
    kb = k*8 - uint(e_bits);
  }
  if( !rs_destuff( a ) || !rs_n ) { rs_free(); return 0; }
  nb = rs_n*8;
  p = rs_from( a, g.pmin );
  if( p<rs_sp*8 ) p = rs_sp*8;
  if( g.fl>m ) {                       // (none resuming before the bit the decoder's own path reaches block fl at:
    uint c = EOBRUN, u;                // the blocks to fl decoded from the damage's zeros, the data after them good)
    rs_seek( kb );
    while( c<g.fl-m ) { u = rs_mcu(); if( !u ) break; c += u; }
    if( (c>=g.fl-m) && (p<rs_pos()) ) p = rs_pos();
  }
  lim = nb-p<RS_WINDOW ? nb : p+RS_WINDOW;
  wmax = qword(mcus)*4 + (1u<<20);
  for( ; p<lim; p++ ) {
    rem = rs_path( p, mcus, work, wmax );
    if( rem==RS_FAIL ) { rs_free(); return 0; }
    if( rem==RS_DEAD ) continue;
    const uint r = rem & ~RS_ODD;      // (the MCUs from p)
    if( !r || (r>=mcus) || (mcus-r<=m) ) continue;
    if( !found ) {
      p0 = p; r0 = r; found = 1;
      if( !(rem & RS_ODD) || (blocks_in_MCU<2) ) break;
      rs_seek( p );                    // (the candidates: to the first MCU's end)
      if( !rs_mcu() ) break;
      lim = rs_pos() + 1;
      continue;
    }
    if( !(rem & RS_ODD) ) { p0 = p; r0 = r; break; }
  }
  if( found && !Ss && !progressive_mode ) {   // (a sequential scan: past its MCUs that decoded from the damage)
    for( uint t=0; t<RS_GBACK; t++ ) {
      const uint j = mcus-r0, R = MCUs_per_row;
      if( (j<R) || (j-R>=m) || rs_in_gap( g.k, j-R ) || (r0<2) ) break;
      rs_seek( p0 );
      if( !rs_mcu_e() || !rs_garbage( j ) ) break;
      p0 = rs_pos(); r0--;
    }
  }
  if( found ) { g.end = rs_raw( a, p0>>3 ); g.rb = p0&7; g.mr = mcus-r0; }
  rs_free();
  return found;
}
// (compressing) a scan with DC values (sequential, or a progressive DC
// first one) whose data ran out at MCU s, short of its last: damage that
// decoded silently, but to fewer MCUs than the data holds (or out of step
// with the blocks of each MCU), so that every MCU after it sits d = the
// scan's MCUs less s places early, and each MCU row ends with the next
// row's first d (a jump in the DC values against the MCU before them).
// The row from which that jump rises (the change point of the row ends'
// jump against the row's typical one, the rows after it RS_DSY_GAIN times
// the rows before on average or more), and in it the column rs_dsy_col()
// finds for the shift there less the rows' before (rs_dsy_before(): an
// earlier damage's): the MCU a resynchronising gap realigns from; ~0u if
// none
enum { RS_DSY_MAXD = 16, RS_DSY_GAIN = 3, RS_DSY_FLOOR = 256 };
int rs_dc( uint c, uint y, uint x ) {
  return ( (x<cpw[c]) && (y<cph[c]) && cpl[c] ) ? int( cpl[c][ (size_t(y)*cpw[c]+x)*64 ] ) : 0;
}
// (rs_desync()) the DC value of component c's block (by, bx) of MCU m in
// the scan's order, if m is one of the scan's
int rs_mdc( uint c, int m, uint yy, uint xx, uint hs, uint vs ) {
  const int R = int(MCUs_per_row);
  if( (m<0) || (m>=R*int(MCU_rows_in_scan)) ) return 0;
  return rs_dc( c, uint(m/R)*vs+yy, uint(m%R)*hs+xx );
}
// the shift of the MCU rows before row cr (decoded MCU m the one m + it
// of the data), from their ends' jump (a shift s > 0: each row ends with
// the next one's first s MCUs, s < 0: begins with the last -s of the row
// before), the column whose jump in the 8 rows before is the greatest, if
// twice a typical one or more, twice the median of the candidates' and 3/2
// the next one's; 0 if none
int rs_dsy_before( uint cr ) {
  const uint R = MCUs_per_row, K = cr<8 ? cr : 8;
  uint ci, c, hs, vs, r, y, yy, x;
  int s, best = 0, nz = 0, zv[2*RS_DSY_MAXD];
  qword bz = 0, b2 = 0;
  if( !K ) return 0;
  for( s=-int(RS_DSY_MAXD); s<=int(RS_DSY_MAXD); s++ ) {
    if( !s || (uint(s<0 ? -s : s)+2>R) ) continue;
    qword zs = 0;
    for( r=cr-K; r<cr; r++ ) {
      qword b = 0, t = 0;
      for( ci=0; ci<uint(comps_in_scan); ci++ ) {
        c = cs_cmp[ci];
        hs = comps_in_scan==1 ? 1 : uint(comp_info[c].h_samp_factor);
        vs = comps_in_scan==1 ? 1 : uint(comp_info[c].v_samp_factor);
        const qword n = qword(R)*hs - 1;
        for( yy=0; yy<vs; yy++ ) {
          y = r*vs + yy;
          qword sum = 0;
          for( x=1; x<R*hs; x++ ) sum += uint( abs( rs_dc(c,y,x) - rs_dc(c,y,x-1) ) );
          t += (sum<<8) / n;
          x = s>0 ? (R-uint(s))*hs : uint(-s)*hs;
          b += uint( abs( rs_dc(c,y,x) - rs_dc(c,y,x-1) ) );
        }
      }
      zs += (b<<16) / (t+256);
    }
    zs /= K;
    zv[nz++] = int( zs<(1u<<30) ? zs : (1u<<30) );
    if( zs>bz ) { b2 = bz; bz = zs; best = s; } else if( zs>b2 ) b2 = zs;
  }
  if( (nz<3) || (bz<2*256) || (2*bz<3*b2) ) return 0;
  return bz>=2*qword( rs_kth( zv, nz, nz/2 ) ) ? best : 0;
}
// the MCU column of row cr from which its MCUs are dl places further on in
// the data than the row above's (dl the shift there less the shift
// before): a block before it matches the block above it (and the block dl
// MCUs on from the one below it, once the DC offset that the damage left
// is taken off), one from it the block dl MCUs on from the one above it
// (and the block below it). The offset per component: the median of a
// block of row cr+1 less the block dl MCUs on from the one two rows above.
// The column with the least mismatch, by the DC values
uint rs_dsy_col( uint cr, int dl ) {
  const uint R = MCUs_per_row, H = MCU_rows_in_scan;
  const bool f = cr+1<H;
  uint ci, c, hs, vs, x, yy, xx, col = 0;
  int off[4] = { 0, 0, 0, 0 }, n;
  long long pre = 0, bp = 0;
  int* a = 0;
  for( ci=0; f && (ci<uint(comps_in_scan)); ci++ ) {
    c = cs_cmp[ci];
    hs = comps_in_scan==1 ? 1 : uint(comp_info[c].h_samp_factor);
    vs = comps_in_scan==1 ? 1 : uint(comp_info[c].v_samp_factor);
    if( !a ) { a = (int*)malloc( sizeof(int)*R*16 ); if( !a ) return 0; }
    n = 0;
    for( x=0; x<R; x++ ) {
      const int m = int((cr+1)*R+x), mp = int((cr-1)*R+x) + dl;
      if( (mp<0) || (mp>=int(R*H)) ) continue;
      for( yy=0; yy<vs; yy++ ) for( xx=0; xx<hs; xx++ )
        a[n++] = rs_mdc( c, m, yy, xx, hs, vs ) - rs_mdc( c, mp, yy, xx, hs, vs );
    }
    off[ci] = n ? rs_kth( a, n, n/2 ) : 0;
  }
  free( a );
  for( x=0; x<R; x++ ) {
    const int i = int(cr*R+x);
    long long g = 0;
    for( ci=0; ci<uint(comps_in_scan); ci++ ) {
      c = cs_cmp[ci];
      hs = comps_in_scan==1 ? 1 : uint(comp_info[c].h_samp_factor);
      vs = comps_in_scan==1 ? 1 : uint(comp_info[c].v_samp_factor);
      for( yy=0; yy<vs; yy++ ) for( xx=0; xx<hs; xx++ ) {
        const int v = rs_mdc( c, i, yy, xx, hs, vs );
        g += abs( v - off[ci] - rs_mdc( c, i-int(R)+dl, yy, xx, hs, vs ) ) - abs( v - rs_mdc( c, i-int(R), yy, xx, hs, vs ) );
        if( f ) {
          const int w = rs_mdc( c, i+int(R), yy, xx, hs, vs );
          g += abs( w - v ) - abs( w - off[ci] - rs_mdc( c, i+dl, yy, xx, hs, vs ) );
        }
      }
    }
    pre += g;
    if( pre>bp ) { bp = pre; col = x+1; }
  }
  return col;
}
uint rs_desync( uint s ) {
  const uint R = MCUs_per_row, H = MCU_rows_in_scan, mcus = R*H, d = mcus-s;
  uint ci, c, hs, vs, r, x, y, yy, cr = 0, col = 0, res = ~0u;
  qword zt = 0, zb = 0, za = 0, t, b, n;
  long long cs, best;
  if( (s>=mcus) || !d || (d>RS_DSY_MAXD) || (H<4) || (R<d+2) || sof_lossless ) return ~0u;
  qword* z = (qword*)malloc( sizeof(qword)*H );
  if( !z ) return ~0u;
  for( r=0; r<H; r++ ) {           // (each row: its ends' jump, in units of its typical jump / 256)
    b = 0; t = 0;
    for( ci=0; ci<uint(comps_in_scan); ci++ ) {
      c = cs_cmp[ci];
      hs = comps_in_scan==1 ? 1 : uint(comp_info[c].h_samp_factor);
      vs = comps_in_scan==1 ? 1 : uint(comp_info[c].v_samp_factor);
      n = qword(R)*hs - 1;
      for( yy=0; yy<vs; yy++ ) {
        y = r*vs + yy;
        qword sum = 0;
        for( x=1; x<R*hs; x++ ) sum += uint( abs( rs_dc(c,y,x) - rs_dc(c,y,x-1) ) );
        t += (sum<<8) / n;
        x = (R-d)*hs;
        b += uint( abs( rs_dc(c,y,x) - rs_dc(c,y,x-1) ) );
      }
    }
    z[r] = (b<<16) / (t+256);
    zt += z[r];
  }
  cs = 0; best = 0; cr = 0;        // (the change point: the cumulated z less its mean least just before it)
  for( r=0; r+1<H; r++ ) {
    cs += (long long)(z[r]*H) - (long long)zt;
    if( cs<best ) { best = cs; cr = r+1; }
  }
  if( cr ) {
    for( r=0; r<cr; r++ ) zb += z[r];
    za = zt-zb;
    zb /= cr; za /= H-cr;
    if( (za>=RS_DSY_GAIN*zb) && (za>=RS_DSY_FLOOR) ) {
      int db = rs_dsy_before( cr ), dl = int(d) - db;
      col = rs_dsy_col( cr, dl ? dl : int(d) );
      if( cr*R+col<s ) res = cr*R+col;
    }
  }
  free( z );
  return res;
}
// (compressing) a progressive AC first scan of one component, damage in
// it decoding to d blocks too many or too few: the blocks after it are the
// image's d blocks before or after. A block's values agree with what the
// image has at its place (its own up to the damage, the place d blocks
// before's after it): with coefficients 1 and 2 (Ss 1), its coefficients
// 1 and 8 with the DC gradients across it (a smooth ramp: the AC value
// against the gradient); above them (Ss > 1), its count of values with the
// magnitude the scans before gave the coefficients below its band there
// (texture in both).
enum { RS_ACD_MAX = 64, RS_ACD_TAIL = 4096 };
// block i has no values in Ss to Se
uint rs_acempty( uint i ) {
  const uint R = MCUs_per_row, c = cs_cmp[0], x = i%R, y = i/R;
  if( (x>=cpw[c]) || (y>=cph[c]) ) return 0;
  const short* b = cpl[c] + (size_t(y)*cpw[c]+x)*64;
  for( int k=int(Ss); k<=int(Se); k++ ) if( b[jpeg_natural_order[k]] ) return 0;
  return 1;
}
// block i's coefficients 1 and 8 against the DC gradients at block j
// (0 at the image's edges); above them, its values counted times the bit
// length of the sum of block j's magnitudes below Ss
long long rs_acag( uint i, long long j ) {
  const uint R = MCUs_per_row, H = MCU_rows_in_scan, c = cs_cmp[0];
  if( (j<0) || (j>=(long long)R*H) ) return 0;
  const uint ix = i%R, iy = i/R, jx = uint(j%R), jy = uint(j/R);
  if( (ix>=cpw[c]) || (iy>=cph[c]) ) return 0;
  const short* b = cpl[c] + (size_t(iy)*cpw[c]+ix)*64;
  long long a = 0;
  if( Ss>1 ) {
    if( (jx>=cpw[c]) || (jy>=cph[c]) ) return 0;
    const short* t = cpl[c] + (size_t(jy)*cpw[c]+jx)*64;
    uint n = 0, e = 0, l = 0;
    for( int k=int(Ss); k<=int(Se); k++ ) n += b[jpeg_natural_order[k]]!=0;
    for( int k=1; k<int(Ss); k++ ) e += uint( abs( int(t[jpeg_natural_order[k]]) ) );
    while( e ) { l++; e >>= 1; }
    return (long long)n * l;
  }
  if( (jx>0) && (jx+1<R) ) a -= (long long)b[1] * ( rs_dc(c,jy,jx+1) - rs_dc(c,jy,jx-1) );
  if( (Se>=2) && (jy>0) && (jy+1<H) ) a -= (long long)b[8] * ( rs_dc(c,jy+1,jx) - rs_dc(c,jy-1,jx) );
  return a;
}
// the agreement over blocks lo to hi - 1 with each being the image's
// block s before it
long long rs_acsum( uint lo, uint hi, int s ) {
  long long t = 0;
  for( uint i=lo; i<hi; i++ ) t += rs_acag( i, (long long)i - s );
  return t;
}
// The scan decoded to block n (n - d its data's: d from the data left
// over, rs_leftn(), else 0: the d of 1 to RS_ACD_MAX times sg its last
// RS_ACD_TAIL blocks or quarter agree the most with): the block after
// which the blocks agree with the image's d before them better than with
// their own places (the cumulated difference's most), back over a run of
// mostly empty blocks just before it (zeros decoded: half of each 4 empty,
// to d + 16 blocks), e_dfl then that block; ~0u if none.
uint rs_acdsy( uint n, int d, int sg ) {
  const uint R = MCUs_per_row, mcus = R*MCU_rows_in_scan;
  if( !progressive_mode || !Ss || Ah || (comps_in_scan!=1) || (n<2*R) || (n>mcus) || (Se<Ss) ) return ~0u;
  const uint T = n/4<RS_ACD_TAIL ? n/4 : RS_ACD_TAIL;
  long long best = 0;
  int s, bs = d;
  if( !d ) for( s=1; s<=int(RS_ACD_MAX); s++ ) { long long t = rs_acsum( n-T, n, s*sg ); if( t>best ) { best = t; bs = s*sg; } }
  if( !bs ) return ~0u;
  long long P = 0, bp = 0;
  uint cp = 0, ps;
  for( uint i=0; i<n; i++ ) {
    P += rs_acag( i, i ) - rs_acag( i, (long long)i - bs );
    if( P>bp ) { bp = P; cp = i+1; }
  }
  if( !cp ) return ~0u;
  const uint pl = uint( bs<0 ? -bs : bs ) + 16;
  for( ps=cp; (ps>4) && (cp-ps<pl); ps-- ) {
    uint e = 0;
    for( uint q=1; q<=4; q++ ) e += rs_acempty( ps-q );
    if( e<2 ) break;
  }
  e_dfl = ps<cp ? cp : 0;
  return ps;
}
// a refinement scan's block i: its coefficients 1 and 2 this scan made
// nonzero (at 1 << Al: the scans before left them 0) agreeing with the DC
// gradients there, each its sign against the gradient's, the gradient at
// most 64
int rs_refag( uint i, uint al ) {
  const uint R = MCUs_per_row, H = MCU_rows_in_scan, c = cs_cmp[0];
  const uint x = i%R, y = i/R;
  if( (x>=cpw[c]) || (y>=cph[c]) ) return 0;
  const short* b = cpl[c] + (size_t(y)*cpw[c]+x)*64;
  const int lo = 1<<al, hi = 2<<al;
  int a = 0, g, v;
  v = abs( int(b[1]) );
  if( (v>=lo) && (v<hi) && (x>0) && (x+1<R) ) {
    g = rs_dc(c,y,x+1) - rs_dc(c,y,x-1); g = g>64 ? 64 : g<-64 ? -64 : g;
    a -= b[1]>0 ? g : -g;
  }
  v = abs( int(b[8]) );
  if( (Se>=2) && (v>=lo) && (v<hi) && (y>0) && (y+1<H) ) {
    g = rs_dc(c,y+1,x) - rs_dc(c,y-1,x); g = g>64 ? 64 : g<-64 ? -64 : g;
    a -= b[8]>0 ? g : -g;
  }
  return a;
}
// (compressing) a progressive AC refinement scan with coefficients 1 and
// 2, decoded to block n with data left over or to its data's end: where
// its blocks' agreement (rs_refag()) changes from its mean to none, the
// block the cumulated agreement is the most above its share of the whole
// at (each its share: P(i)^2 / i the most); ~0u if none
// a b in 128 bits: its high and low 64 bits
static void rs_mul64( unsigned long long a, unsigned long long b, unsigned long long& h, unsigned long long& w ) {
  const unsigned long long m = 0xFFFFFFFFu, ll = (a&m)*(b&m), lh = (a&m)*(b>>32), hl = (a>>32)*(b&m);
  const unsigned long long mid = (ll>>32) + (lh&m) + (hl&m);
  w = (mid<<32) | (ll&m);
  h = (a>>32)*(b>>32) + (lh>>32) + (hl>>32) + (mid>>32);
}
uint rs_refdsy( uint n, uint al ) {
  const uint R = MCUs_per_row, mcus = R*MCU_rows_in_scan;
  if( !progressive_mode || (Ss!=1) || !Ah || (comps_in_scan!=1) || (n<2*R) || (n>mcus) || (n>(1u<<26)) ) return ~0u;
  long long tot = 0, P = 0, pc = 0;
  unsigned long long bh = 0, bw = 0;   // (the best P^2: its high and low 64 bits)
  uint i, cp = 0, bi = 1;
  for( i=0; i<n; i++ ) tot += rs_refag( i, al );
  for( i=0; i<n; i++ ) {               // (the most P^2 / i: the blocks before agreeing, those after not at all)
    P += rs_refag( i, al );
    if( P<=0 ) continue;
    // (P under 2^34, bi and i+1 under 2^27: P^2 bi and the best's times i+1 under 2^95)
    unsigned long long lh, lw, xh, xw, yh, yw;
    rs_mul64( (unsigned long long)P, (unsigned long long)P, lh, lw );
    rs_mul64( lw, bi, xh, xw ); xh += lh*bi;
    rs_mul64( bw, i+1, yh, yw ); yh += bh*(i+1);
    if( (xh>yh) || ((xh==yh) && (xw>yw)) ) { bh = lh; bw = lw; bi = i+1; cp = i+1; pc = P; }
  }
  // (a row on each side, and the blocks after agreeing a quarter as much as those before at most)
  const uint ok = cp && (cp>=R) && (n-cp>=R) && (pc>0) && ( (tot-pc)*4*(long long)cp <= pc*(long long)(n-cp) );
  return ok ? cp : ~0u;
}
// (compressing) a refinement scan of component c (cs_cmp[0]) out of step
// (data left over, or its data ran out at block n): the earliest of the
// refinement scans of c before it (none with gaps) and it whose blocks
// from some on look decoded from damage (rs_refdsy() for the values it
// made nonzero: those of its Al's magnitude), its index in blame (the
// scan's own: n_spans - 1) and the block; ~0u if none
uint rs_refcause( uint n, uint& blame ) {
  const uint c = cs_cmp[0], mcus = MCUs_per_row*MCU_rows_in_scan;
  uint j, cp;
  if( c>=4 ) return ~0u;
  for( j=0; j<e_rhn[c]; j++ ) {
    cp = rs_refdsy( mcus, e_rha[c][j] );
    if( cp!=~0u ) { blame = e_rhk[c][j]; return cp; }
  }
  cp = rs_refdsy( n, Al );
  if( cp!=~0u ) blame = n_spans-1;
  return cp;
}
// (compressing) the blocks the data after the scan's last one decodes to
// (from the reader's next bit to the marker), RS_DEAD if it does not
uint rs_leftn( void ) {
  const uint mcus = MCUs_per_row * MCU_rows_in_scan;
  qword a = at(), work = 0;
  uint k = uint(e_bits+7)>>3, q, rem;
  if( !t_src || (a>t_len) ) return RS_DEAD;
  for( q=0; q<k; q++ ) {               // (the bytes the buffered bits are from: a stuffed FF's two, and its fill)
    if( !a ) return RS_DEAD;
    if( (a>=2) && (t_src[a-1]==0) && (t_src[a-2]==0xFF) ) { a -= 2; while( a && (t_src[a-1]==0xFF) ) a--; }
    else a--;
  }
  if( !rs_destuff( a ) || !rs_n || (k*8<uint(e_bits)) ) { rs_free(); return RS_DEAD; }
  rem = rs_path( k*8 - uint(e_bits), mcus, work, qword(mcus)*4 + (1u<<20) );
  rs_free();
  if( (rem==RS_DEAD) || (rem==RS_FAIL) ) return RS_DEAD;
  return (rem & ~RS_ODD) + EOBRUN;
}
// (compressing) data left after the scan's last block: buffered bits of
// a byte, or a byte before the marker (not a fill FF's)
uint rs_left( void ) {
  if( e_short ) return 0;
  if( e_bits>=8 ) return 1;
  if( e_marker || e_eof || !t_src ) return 0;
  qword q = at();
  if( q>=t_len ) return 0;
  if( t_src[q]!=0xFF ) return 1;
  qword r = q+1;
  while( (r<t_len) && (t_src[r]==0xFF) ) r++;
  return (r<t_len) && (t_src[r]==0);
}
// (pjpg, version 25) a captured scan with DC values (sequential, or a
// progressive DC first one), its data to MCU mend: each resynchronising
// gap's stretch (from the MCU it resumes at to the scan's next gap or
// mend) decoded with the DC predictions 0 has each component's DC values
// moved by the median of the jumps across its top: from each block above
// it in the MCUs before the gap (in none of the scan's gaps) to the block
// below in the stretch, at most RS_SEAM of them; none, or a value then out
// of a short's range, 0; a stretch of fewer than RS_REBMIN MCUs, 0 (its
// moves cost more than they save: a 2 KB image's 8 MCUs, 3 to 5 bytes).
// The moves are the predictions at the resume (g.dcp), so that the
// writer's DC differences are the data's
enum { RS_SEAM = 4096, RS_REBMIN = 32 };
int rs_seam[RS_SEAM];
uint rs_in_gap( uint gk, uint m ) {
  for( uint i=0; i<n_gp; i++ ) if( (gp[i].k==gk) && (m>=gp[i].ms) && (m<gp[i].mr) ) return 1;
  return 0;
}
// the k-th least of a[0..n)
int rs_kth( int* a, int n, int k ) {
  int lo = 0, hi = n-1;
  while( lo<hi ) {
    int pv = a[lo+(hi-lo)/2], i = lo, j = hi;
    while( i<=j ) {
      while( a[i]<pv ) i++;
      while( a[j]>pv ) j--;
      if( i<=j ) { int t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
    }
    if( k<=j ) hi = j; else if( k>=i ) lo = i; else break;
  }
  return a[k];
}
void rs_rebase( uint gk, uint mend ) {
  const uint R = MCUs_per_row;
  uint i, j, j0, s1, r1, blkn, ci, c, n, x, y;
  int o, v;
  for( i=0; i<n_gp; i++ ) {
    pj_gap& g = gp[i];
    if( (g.k!=gk) || (g.rs!=1) || !g.got ) continue;
    for( ci=0; ci<4; ci++ ) g.dcp[ci] = 0;
    r1 = ( (i+1<n_gp) && (gp[i+1].k==gk) && (gp[i+1].ms<mend) ) ? gp[i+1].ms : mend;
    if( g.mr+RS_REBMIN>r1 ) continue;
    s1 = g.ms+R<r1 ? g.ms+R : r1;
    j0 = g.mr>R ? g.mr : R;
    for( ci=0; ci<uint(comps_in_scan); ci++ ) {
      c = cs_cmp[ci];
      n = 0;
      for( j=j0; (j<s1) && (n<RS_SEAM); j++ ) {
        if( rs_in_gap( gk, j-R ) ) continue;
        cap_mcu_at( j/R, j%R );
        for( blkn=0; (blkn<uint(blocks_in_MCU)) && (n<RS_SEAM); blkn++ ) {
          if( (cap_c[blkn]!=c) || ((comps_in_scan>1) && cap_by[blkn]) || (cblk[blkn]==cap_junk) ) continue;
          y = comps_in_scan==1 ? j/R : (j/R)*uint(comp_info[c].v_samp_factor);
          x = comps_in_scan==1 ? j%R : (j%R)*uint(comp_info[c].h_samp_factor) + cap_bx[blkn];
          if( !y ) continue;
          rs_seam[n++] = ( int(cpl[c][ (size_t(y-1)*cpw[c]+x)*64 ]) >> Al ) - ( int(cblk[blkn][0]) >> Al );
        }
      }
      if( !n ) continue;
      o = rs_kth( rs_seam, int(n), int(n-1)/2 );
      if( !o ) continue;
      for( j=g.mr; (j<r1) && o; j++ ) {        // (each value then in a short's range, or none moved)
        cap_mcu_at( j/R, j%R );
        for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
          if( (cap_c[blkn]!=c) || (cblk[blkn]==cap_junk) ) continue;
          v = int(cblk[blkn][0]) + o*(1<<Al);
          if( (v<-32768) || (v>32767) ) { o = 0; break; }
        }
      }
      if( !o ) continue;
      for( j=g.mr; j<r1; j++ ) {
        cap_mcu_at( j/R, j%R );
        for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ )
          if( (cap_c[blkn]==c) && (cblk[blkn]!=cap_junk) ) cblk[blkn][0] = short( int(cblk[blkn][0]) + o*(1<<Al) );
      }
      g.dcp[ci] = o;
    }
  }
}
// (pjpg) a scan's data gone bad at MCU m (or out of step from it): the MCUs
// just before it that decoded from the damage too, garbage whose values the
// model's fits would learn from, at a cost far past their bytes as they are
// (a 4:2:0 image with 16 bytes zeroed: 2.5 KB more in its edge values, its
// predictions off to the image's end): each with a block of the scan's
// band (an AC first scan's, or 1 to 63) that looks it (rs_gblk()). The
// first of them (at most RS_GBACK, after the scan's gaps before m and in
// m's restart interval, none in the first MCU row): where a gap over the
// damage starts
enum { RS_GBACK = 4, RS_GMUL = 3, RS_GMIN = 16 };
uint rs_gstart( uint gk, uint m ) {
  const uint R = MCUs_per_row, ri = restart_interval;
  const int kl = progressive_mode ? (Ss ? int(Ss) : 64) : 1, kh = progressive_mode ? int(Se) : 63;
  uint j = m, lo = ri ? m/ri*ri : 0, i, blkn, c, x, y, vs, bad;
  if( kl>kh ) return m;
  for( i=0; i<n_gp; i++ ) if( (gp[i].k==gk) && (gp[i].mr<=m) && (gp[i].mr>lo) ) lo = gp[i].mr;
  while( (j>lo) && (m-j<RS_GBACK) && ((j-1)/R>0) ) {
    const uint jj = j-1;
    cap_mcu_at( jj/R, jj%R );
    bad = 0;
    for( blkn=0; (blkn<uint(blocks_in_MCU)) && !bad; blkn++ ) {
      c = cap_c[blkn];
      if( cblk[blkn]==cap_junk ) continue;
      vs = comps_in_scan==1 ? 1 : uint(comp_info[c].v_samp_factor);
      y = comps_in_scan==1 ? jj/R : (jj/R)*vs + cap_by[blkn];
      x = comps_in_scan==1 ? jj%R : (jj%R)*uint(comp_info[c].h_samp_factor) + cap_bx[blkn];
      bad = rs_gblk( c, x, y, vs, rs_band( cblk[blkn], kl, kh ), kl, kh );
    }
    if( !bad ) break;
    j = jj;
  }
  return j;
}
// (pjpg) the resynchronising gap gp[gp_i] (rs 1), from MCU m: the bytes to
// its end unread, then that byte's bits after the first rb (pre the byte's
// first rb bits, after a 1); the predictions 0. 0 if it cannot be
uint gap_resync( uint m ) {
  pj_gap& g = gp[gp_i];
  const uint mcus = MCUs_per_row * MCU_rows_in_scan;
  uint c, d, i;
  if( (g.mr<=m) || (g.mr>=mcus) || (g.rb>7) || restart_interval || arith_code || e_marker || e_eof ) return 0;
  g.log = slog_n;
  e_bits = 0; e_buf = 0; e_short = 0;
  if( at()>g.end ) return 0;
  while( at()<g.end ) { if( get()==uint(-1) ) { e_eof = 1; return 0; } e_bytes++; }
  g.pre = 1;
  if( g.rb ) {
    c = get();
    if( c==uint(-1) ) { e_eof = 1; return 0; }
    e_bytes++;
    if( c==0xFF ) {                      // (a stuffed FF: its 00, and any fill before)
      do { d = get(); if( d==uint(-1) ) { e_eof = 1; return 0; } e_bytes++; } while( d==0xFF );
      if( d!=0 ) return 0;
    }
    e_buf = c; e_bits = 8 - int(g.rb);
    g.pre = (1u<<g.rb) | (c >> (8-g.rb));
  }
  for( i=0; i<4; i++ ) last_dc_val[i] = 0;
  EOBRUN = 0;
  g.got = 1;
  return 1;
}

// (pjpg, version 52) The intervals a scan's restart markers may follow
// when not the DRI's: libjpeg turns a restart interval given in MCU rows
// into each scan's MCUs (per_scan_setup(): the rows times its MCUs in a
// row), and writes a DRI before a scan whose interval differs; mozjpeg
// (4.1.5, a progressive file's scans optimised) writes the first scan's
// alone. Each is the DRI's taken as rows of the frame's MCUs or of a
// component's blocks, times this scan's MCUs in a row (65535 at most), and
// not the DRI's.
void rix_cands( void ) {
  uint w[5], nw = 0, i, j;
  rix_n = 0;
  w[nw++] = uint(jdiv_round_up( int(image_width), max_h_samp_factor*du_side() ));
  for( i=0; (i<uint(num_components)) && (i<4); i++ ) w[nw++] = comp_info[i].width_in_blocks;
  for( i=0; i<nw; i++ ) {
    if( !w[i] || (restart_interval % w[i]) ) continue;
    qword r = qword(restart_interval / w[i]) * MCUs_per_row;
    if( r>65535 ) r = 65535;
    if( !r || (r==restart_interval) ) continue;
    for( j=0; (j<rix_n) && (rix_c[j]!=uint(r)); j++ ) {}
    if( j<rix_n ) continue;
    for( j=rix_n; (j>0) && (rix_c[j-1]>uint(r)); j-- ) rix_c[j] = rix_c[j-1];
    rix_c[j] = uint(r); rix_n++;
  }
}
// at an MCU's start: only pad bits before a restart marker (the bits
// fetched to the marker or to a whole byte past them)
uint rix_rst( void ) {
  if( (e_bits<8) && !e_marker && !e_eof ) fill_bit_buffer( 0 );
  return (e_bits<8) && ((e_marker & 0xF8)==M_RST0);
}
// before MCU m (no restart yet in the scan): an interval shorter than the
// DRI's that ends here at a restart marker, no end-of-band run going on;
// or, where the DRI's ends, the shortest longer one if no marker is next
// (the data goes on), or the one an end-of-band run going on ends at if
// one is (no conforming encoder runs past a restart marker); either
// settles the scan's
void rix_check( uint m ) {
  uint i;
  if( !m ) return;
  if( restarts_to_go==0 ) {
    const uint r = rix_rst();
    for( i=0; i<rix_n; i++ )
      if( (rix_c[i]>m) && (!r || (EOBRUN==rix_c[i]-m)) ) { restart_interval = rix_c[i]; restarts_to_go = rix_c[i] - m; break; }
    rix_n = 0;
    return;
  }
  for( i=0; (i<rix_n) && (rix_c[i]<=m); i++ )
    if( (rix_c[i]==m) && !EOBRUN && rix_rst() ) { restart_interval = m; restarts_to_go = 0; rix_n = 0; return; }
}

// Decode the entropy-coded segment that follows the SOS just parsed.
// Returns the marker that ended it, or 0 at end of input.
uint decode_scan( void ) {
  uint row,col,i,mcu_ok;
  e_dsy = ~0u; e_gst = ~0u; e_left = 0; e_dfl = 0; e_blame = ~0u; e_bdsy = ~0u;
  if( sof_ls ) return decode_scan_ls();   // (pjpg) JPEG-LS: jls.inc

  bits_init();
  e_bytes = 0; e_blocks = 0; e_mcus = 0; n_rst_seen = 0; e_resync = 0;
  // ar_dead is a verdict on ONE scan, and it was only ever cleared by
  // arith_reset_coder() -- which decode_scan calls on the arithmetic branch
  // alone, while the report below reads it for every scan.  So one arithmetic
  // scan that died condemned every later scan in the same parser, Huffman
  // included.  Invisible to pjpg, which parses one file per process; fatal to
  // anything that reuses a parser, which is what a stream detector does.
  ar_dead = 0; e_pad = 0;
  EOBRUN = 0;
  for( i=0; i<4; i++ ) last_dc_val[i] = 0;
  restarts_to_go = restart_interval;
  e_scan_ok = 1;
  e_cut = 0; e_cut_mcus = 0; e_bad_at = 0;
  // (pjpg) capturing a scan whose data the input's end cuts short: the MCUs
  // it holds whole, and no more (cap_undo_mcu()); of an arithmetic-coded
  // one, those decoded before the coder fetched a byte past the end
  uint cutting = f_capture && f_cut;
  uint sl0;
  // (pjpg) gaps: this scan's (the capture's span is spans[n_spans-1]), the
  // MCUs of the one being skipped still to go, where the scan went bad
  uint gk = n_spans - 1, gskip = 0, m, short_at = ~0u, dead_at = ~0u;
  e_bad_mcu = 0;
  e_zr = e_zr0 = 7; e_zrm[0] = e_zrm[1] = e_zrm[2] = ~0u;

  // Every way per_scan_setup() can fail is a hard error in libjpeg -- a zero
  // dimension, or an MCU carrying more than the 10 data units T.81 A.2.3
  // allows ("Sampling factors too large for interleaved scan").  The early
  // return jumps over the counters at the bottom of this function, so without
  // recording the verdict here the scan is detected and then forgotten.
  if( !per_scan_setup() ) {
    pjpg_warn( "scan geometry is unusable, skipping its data" );
    n_nonconf++; n_scan_bad++;
    e_scan_ok=0; return next_marker_now();
  }
  if( !scan_tables_ready() ) {
    pjpg_err( E_BADDHT, "a Huffman table this scan uses is missing or bogus" );
    n_scan_bad++;
    e_scan_ok=0; return next_marker_now();
  }
  if( !arith_code ) scan_bind_tables();
  else { arith_reset_stats(); arith_reset_coder(); }
  rix_n = 0;
  if( f_capture && f_rix && restart_interval && !arith_code && !sof_lossless ) rix_cands();

  // A refinement scan needs to know which coefficients earlier scans made
  // nonzero; allocate that the first time a progressive frame needs it.
  if( progressive_mode && (nz_on==0) ) {
    if( !nz_alloc() ) pjpg_warn( "image too large for the coefficient map, refinement scans will be approximate" );
  }
  nz_ci = cs_cmp[0];
  if( f_capture && !cap_scan_begin() ) { e_scan_ok=0; n_scan_bad++; return next_marker_now(); }
  // (pjpg) a lossless scan's restart interval is whole MCU rows (libjpeg-turbo
  // refuses others): the predictions start again at each
  if( sof_lossless && restart_interval && (restart_interval % MCUs_per_row) ) {
    pjpg_warn( "lossless restart interval is not a multiple of the MCU row" );
    e_scan_ok=0; n_scan_bad++; return next_marker_now();
  }

  for( row=0; row<MCU_rows_in_scan; row++ ) {
    for( col=0; col<MCUs_per_row; col++ ) {

      if( gskip ) { gskip--; continue; }
      m = row*MCUs_per_row + col;
      sl0 = slog_n;   // (a cut undoes this MCU's entries, and a restart's before it)
      if( restart_interval ) {
        if( rix_n && !n_rst_seen ) rix_check( m );   // (version 52)
        if( restarts_to_go==0 ) {
          if( !process_restart() ) {
            if( cutting && e_eof && !e_marker ) {   // the input ended at the restart
              slog_n = sl0; e_cut = 1; e_cut_mcus = m;
              goto done;
            }
            pjpg_warn( "entropy data ended before all MCUs were decoded" );
            e_scan_ok = 0; e_bad_mcu = m ? m-1 : 0;   // (the marker after the interval before)
            goto done;
          }
          short_at = dead_at = ~0u;
        }
        restarts_to_go--;
      }
      if( f_capture && gp_i<n_gp && gp[gp_i].k==gk && gp[gp_i].ms==m && !sof_lossless ) {
        pj_gap& g = gp[gp_i];
        for( uint q=0; q<uint(comps_in_scan); q++ ) e_gapc |= 1u<<cs_cmp[q];
        if( g.rs==2 ) g.rs = rs_find( m ) ? 1 : 0;   // (none found: to the marker)
        if( !(g.rs ? gap_resync( m ) : gap_skip( m )) ) { e_scan_ok = 0; e_bad_mcu = m; goto done; }
        if( Ss && !Ah && (comps_in_scan==1) && (cs_cmp[0]<4) && (e_gbn[cs_cmp[0]]<RS_GBMAX) ) {   // (an AC first scan: its blocks' history broken for later refinement scans)
          pj_gbrk& h = e_gb[cs_cmp[0]][e_gbn[cs_cmp[0]]++];
          h.k = gk; h.ms = m; h.mr = g.mr; h.ss = byte(Ss); h.se = byte(Se);
        }
        gskip = g.mr - m - 1;
        gp_i++;
        restarts_to_go = 0;
        rix_n = 0;   // (the DRI's interval, as before version 52)
        continue;
      }

      nz_pos = row*MCUs_per_row + col;    // only meaningful when non-interleaved

      if( sof_lossless ) {
        if( f_capture ) { cap_mcu_at( row, col ); mcu_ok = cap_mcu_ll(); }
        else mcu_ok = dec_mcu_ll();
      } else if( f_capture && arith_code ) {
        cap_mcu_at( row, col );
        if( progressive_mode==0 )   mcu_ok = cap_ar_mcu_seq();
        else if( Ss==0 )            mcu_ok = (Ah==0) ? cap_ar_mcu_dc_first() : cap_ar_mcu_dc_refine();
        else                        mcu_ok = (Ah==0) ? cap_ar_mcu_ac_first() : cap_ar_mcu_ac_refine();
      } else if( f_capture ) {
        cap_mcu_at( row, col );
        if( progressive_mode==0 ) { mcu_ok = cap_mcu_seq(); if( e_zr!=e_zr0 ) zr_mark( m ); }
        else if( Ss==0 )            mcu_ok = (Ah==0) ? cap_mcu_dc_first() : cap_mcu_dc_refine();
        else                        mcu_ok = (Ah==0) ? cap_mcu_ac_first() : cap_mcu_ac_refine();
      } else if( arith_code ) {
        if( progressive_mode==0 )   mcu_ok = ar_mcu_seq();
        else if( Ss==0 )            mcu_ok = (Ah==0) ? ar_mcu_dc_first() : ar_mcu_dc_refine();
        else                        mcu_ok = (Ah==0) ? ar_mcu_ac_first() : ar_mcu_ac_refine();
      } else {
        if( progressive_mode==0 )   mcu_ok = dec_mcu_seq();
        else if( Ss==0 )            mcu_ok = (Ah==0) ? dec_mcu_dc_first() : dec_mcu_dc_refine();
        else                        mcu_ok = (Ah==0) ? dec_mcu_ac_first() : dec_mcu_ac_refine();
      }
      e_mcus++;
      if( cutting && e_eof && !e_marker ) {
        // the input has ended: an MCU that took padding for data is undone,
        // and the scan is cut before it (arithmetic: any MCU that fetched a
        // byte past the end, whose decisions may hang on it)
        if( e_short || arith_code ) {
          cap_undo_mcu(); slog_n = sl0; zr_mark( ~0u );
          e_cut = 1; e_cut_mcus = row*MCUs_per_row + col;
          goto done;
        }
        if( mcu_ok==0 ) { e_scan_ok=0; goto done; }
        continue;
      }
      if( e_short && short_at==~0u ) short_at = m;
      if( ar_dead && dead_at==~0u ) dead_at = m;
      if( mcu_ok==0 || e_eof ) { e_scan_ok=0; e_bad_mcu = m; goto done; }

      // Once the entropy data has run out, every further MCU is decoded
      // against the zero padding fill_bit_buffer() substitutes -- so it
      // consumes no input, and the number of them is whatever the frame header
      // claimed.  A 155-byte file declaring 65535x65535 buys 67 million, and
      // since nothing is read, nothing yields: neither f_quit nor any limit the
      // frontend keeps can interrupt it.  Chaining scan headers multiplies it,
      // so 395 bytes cost 34 seconds and 13 KB would cost hours.
      //
      // libjpeg pads to the end of the frame too, and matching it is worth
      // more than the microseconds saved by stopping the moment the data ends
      // -- a progressive refinement scan reads the nonzero map the padded MCUs
      // of the scan before it left behind.  So this is a ceiling, not a cut:
      // high enough that no file whose declared size bears any relation to its
      // data can reach it, low enough that one that does not costs a few
      // milliseconds.  restarts_to_go is left alone; process_restart() clears
      // e_short, so real data resuming at an RSTn resets the count with it.
      if( e_short ) {
        if( ++e_pad > E_PAD_LIMIT ) { e_scan_ok=0; e_bad_mcu = m; goto done; }
      } else e_pad = 0;
    }
  }

done:
  // every MCU whole, and the input ended before a marker: cut after them
  // (the bit reader may not have looked that far yet: a read ahead to the
  // marker or the end leaves the padding bits where cap_pad() finds them)
  if( cutting && !e_cut && e_scan_ok && !e_marker && !e_eof && !e_short ) {
    if( !arith_code ) fill_bit_buffer( 0 );
    else while( !e_marker && !e_eof ) ar_byte();   // (the coder's flush bytes, to the marker or the end)
  }
  if( cutting && !e_cut && e_scan_ok && e_eof && !e_marker && !e_short ) {
    e_cut = 1; e_cut_mcus = MCUs_per_row * MCU_rows_in_scan;
  }
  if( f_capture && !arith_code && !e_cut ) cap_pad();
  if( f_capture && sof_lossless ) cap_ll_undiff();
  if( f_capture && n_gp && !arith_code && !restart_interval && !sof_lossless && !Ss && !Ah )
    rs_rebase( gk, e_cut ? e_cut_mcus : MCUs_per_row * MCU_rows_in_scan );
  if( f_capture && !f_noleft && e_scan_ok && !e_cut && !e_short && !arith_code && !restart_interval && !sof_lossless && progressive_mode && Ss && !Ah && rs_left() ) {
    const uint ln = rs_leftn();          // (an AC first scan: its blocks out of step by those)
    e_dsy = rs_acdsy( MCUs_per_row*MCU_rows_in_scan, (ln!=RS_DEAD) && ln && (ln<=MCUs_per_row*MCU_rows_in_scan/2) ? int(ln) : 0, 1 );
    if( e_dsy!=~0u ) { e_left = 1; e_scan_ok = 0; e_bad_mcu = MCUs_per_row*MCU_rows_in_scan - 1; pjpg_warn( "data left over after the scan's last block, its blocks out of step" ); }
  }
  // (a refinement scan, its component's history whole: the damage its or
  // an earlier refinement scan's, rs_refcause(); one with gaps before in its
  // component's scans is gap_deps()')
  if( f_capture && !f_noleft && e_scan_ok && !e_cut && !e_short && !arith_code && !restart_interval && !sof_lossless && progressive_mode && (Ss==1) && Ah && !(e_gapc & (1u<<cs_cmp[0])) && rs_left() ) {
    uint bl = ~0u;
    const uint cp = rs_refcause( MCUs_per_row*MCU_rows_in_scan, bl );
    if( cp!=~0u ) {
      if( bl==gk ) { e_dsy = cp; e_left = 1; e_scan_ok = 0; e_bad_mcu = MCUs_per_row*MCU_rows_in_scan - 1; }
      else { e_blame = bl; e_bdsy = cp; }
      pjpg_warn( "data left over after the scan's last block, its blocks out of step" );
    }
  }
  if( e_short && !e_cut ) {
    // (pjpg) damage that decoded but left the MCUs out of step: where
    if( f_capture && e_scan_ok && (short_at!=~0u) && !arith_code && !restart_interval && !sof_lossless && !Ah && !Ss )
      e_dsy = rs_desync( short_at );
    else if( f_capture && e_scan_ok && (short_at!=~0u) && !arith_code && !restart_interval && !sof_lossless && !Ah && Ss && progressive_mode && !f_noleft
             && (short_at+RS_ACD_MAX>=MCUs_per_row*MCU_rows_in_scan) )   // (a shift's few short, not a marker's cut)
      { e_dsy = rs_acdsy( short_at, 0, -1 ); e_left = e_dsy!=~0u; }
    else if( f_capture && e_scan_ok && (short_at!=~0u) && !arith_code && !restart_interval && !sof_lossless && Ah && (Ss==1) && progressive_mode && !f_noleft
             && !(e_gapc & (1u<<cs_cmp[0])) ) {   // (a refinement scan: as with data left over)
      uint bl = ~0u;
      const uint cp = rs_refcause( short_at, bl );
      if( cp!=~0u ) { if( bl==gk ) { e_dsy = cp; e_left = 1; } else { e_blame = bl; e_bdsy = cp; } }
    }
    pjpg_warn( "entropy data ran out before the scan was complete" );
    if( e_scan_ok && short_at!=~0u ) e_bad_mcu = short_at;
    e_scan_ok = 0;
  }
  if( ar_dead )  {
    pjpg_warn( "bad arithmetic code in the scan" );
    if( e_scan_ok && dead_at!=~0u ) e_bad_mcu = dead_at;
    e_scan_ok = 0;
  }

  if( f_capture && !e_scan_ok && !arith_code && !sof_lossless && !Ah )
    e_gst = rs_gstart( gk, e_dsy!=~0u ? e_dsy : e_bad_mcu );
  if( f_capture && progressive_mode && Ss && Ah && (comps_in_scan==1) && (cs_cmp[0]<4) && (e_rhn[cs_cmp[0]]<16) ) {
    const uint c = cs_cmp[0];
    e_rhk[c][e_rhn[c]] = gk; e_rha[c][e_rhn[c]] = byte(Al); e_rhn[c]++;
  }
  n_scan_dec++;
  if( e_scan_ok==0 ) n_scan_bad++;
  pf( "  scan %u: %s%s, %u MCUs, %u blocks, %u entropy bytes",
      n_scan_dec,
      arith_code ? "arithmetic" : "Huffman",
      progressive_mode ? ((Ss==0) ? ((Ah==0)?" progressive DC":" progressive DC refine")
                                  : ((Ah==0)?" progressive AC":" progressive AC refine"))
                       : " sequential",
      e_mcus, e_blocks, e_bytes );
  if( n_rst_seen ) pf( ", %u restarts", n_rst_seen );
  if( e_resync )   pf( ", resync +%u", e_resync );
  pf( "%s\n", e_scan_ok ? "" : "  [INCOMPLETE]" );

  return next_marker_now();
}

//=============================================================================
// (pjpg) Capture: the coefficients and the side information of every scan.
//
// With f_capture set, decode_scan() decodes through the cap_mcu_* functions
// below instead of the parsing ones above. They are libjpeg's decoders
// (jdhuff.c decode_mcu, jdphuff.c decode_mcu_DC_first, _DC_refine,
// _AC_first, _AC_refine) storing into coefficient planes, one per component,
// 64 shorts per block in natural order, sized in whole MCUs of the frame
// (cpw x cph blocks). JCOEF arithmetic wraps as libjpeg's does. An
// arithmetic-coded scan goes through cap_ar_mcu_* (jdarith.c's), logging
// nothing.
//
// Besides the coefficients, what they do not determine goes into the side
// log (slog), one byte per entry, in the order the scan writer (jwrite.inc)
// will ask for it: the padding bits at each byte alignment (before a restart
// marker, and at the end of the scan), and for progressive AC scans, at
// every block that ends its band, whether the end-of-band run was over there
// (EOBRUN == 0 after the block). The scans' byte spans are in spans[].
//
// The planes can also belong to someone else (cap_own 0): the codec points
// the parser that walks a header blob at its own planes, for the writer.
//=============================================================================

uint   f_capture;
short* cpl[4];             // coefficient planes by component (comp_info index)
uint   cpw[4], cph[4];     // their size in blocks
uint   cap_own;            // this parser allocated them
uint   cap_mcux, cap_mcuy; // the frame's MCU grid
short* cblk[10];           // the current MCU's blocks
short  cap_junk[64];       // where a block outside the planes goes
// the shorts of a data unit in the planes: a block's 64, a lossless
// frame's sample (its 16 bits) 1
uint du_area( void ) { return sof_lossless ? 1 : 64; }
byte   cap_bx[10], cap_by[10], cap_c[10];
// the planes' size, at most: a DCT image's blocks (2^24 since archive
// version 48, 2^22 before: indices to 2^30 coefficients), a lossless one's
// samples
enum { CAP_MAX_BLOCKS = 1<<24, CAP_MAX_SAMPLES = 1<<28 };

byte*  slog;               // the side log
uint   slog_n, slog_cap, slog_bad;

struct pj_span {
  qword pos;               // the first byte after the SOS segment
  qword end;               // the FF of the marker that ended the scan
                           // (a cut scan: the input's end)
  uint  log_beg;           // the scan's first side log entry
  uint  ok;                // the scan decoded without complaint
  uint  cut;               // the input ended inside the scan, or before the
  uint  cut_mcus;          // marker after it; the MCUs it holds whole
  qword bad;               // (a JPEG-LS scan) where the line its data went
                           // bad in starts (0: not known)
  uint  bad_mcu;           // (not ok) the MCU its data went bad in, as far
                           // as decode_scan() can tell
  uint  ri;                // its restart interval (0: none)
  uint  rix;               // (version 52) ri not the DRI's (rix_check())
  uint  rsok;              // a gap in it may resynchronise (version 23: rs_find())
  uint  left;              // (not ok) dsy a progressive scan's guess from its blocks
                           // (rs_acdsy(), rs_refcause()), else 0
  uint  dfl;               // (not ok) where a gap from dsy resumes at the earliest
                           // (rs_acdsy()'s e_dfl), else 0
  uint  dsy;               // (not ok, its data ran out) the MCU its data went
                           // out of step at, as rs_desync() finds it, else ~0u
  uint  gst;               // (not ok) where a gap over its damage starts (rs_gstart()), else ~0u
  uint  zm;                // (version 81, a sequential Huffman scan) how its blocks end their
                           // zeros: 0 libjpeg's, 1, 2 (zr_fits()'s bits 1, 2; zr_pick())
};

// (pjpg) Gaps (version 22): stretches of scan data the capture leaves
// undecoded, damaged, and the writer copies. The compressor gives each its
// scan (k, spans[]' index) and its first MCU (ms), in order; the capture
// skips from that MCU to the marker that ends the gap, a restart marker
// (whose number says how many intervals it skipped) or the marker after
// the scan, and fills in the MCU it resumes at (mr: past the restart
// marker; the scan's MCUs at its end), where that marker's FF is (end),
// where the side log was at its start (log) and got. Markers below C0
// damage made (and restart markers out of place) are data to it.
// (Version 23) A resynchronising gap (rs 1) ends inside the scan instead,
// where the compressor's search (rs 2, rs_find()) found the data whole
// again: at byte end, after its first rb bits (pre: 1 and those bits, the
// capture's for the writer, gap_resync()). (Version 24) In a progressive
// AC refinement scan, at a block from lo to hi (rs_find_ref()); its data
// resuming at byte pmin or after (the compressor's, after a try that did
// not write again).
struct pj_gap { uint k, ms, mr, got, log; qword end; uint rs, rb, pre, lo, hi; qword pmin;
                uint fl;           // (rs 2, the compressor's) none resuming before block fl, else 0
                uint gs;           // (the compressor's) a resynchronising one not yet moved back (gap_add())
                int dcp[4]; };     // (version 25) a resynchronising one's DC predictions at
                                   // its resume, each component of the scan's (rs_rebase())
pj_gap* gp;
uint    n_gp, gp_i;
uint    e_bad_mcu;         // (decode_scan(), not ok) where the data went bad
uint    e_zr, e_zr0;       // (decode_scan(), a sequential Huffman scan, version 81) the ways
                           // (zr_fits()) its blocks ended, every one; before the last MCU
uint    e_zrm[3];          // each way's first MCU whose blocks did not (~0u: none)
uint    e_gapc;            // (compressing) the components of the scans so far with gaps
enum { RS_GBMAX = 64 };
struct pj_gbrk { uint k, ms, mr; byte ss, se; };
pj_gbrk e_gb[4][RS_GBMAX]; // (compressing) each component's AC first scans' gaps so far (to RS_GBMAX):
uint    e_gbn[4];          // their scans, MCUs and bands (rs_find_ref()'s stops)
uint    e_rhn[4], e_rhk[4][16];  // (compressing) each component's refinement scans so far
byte    e_rha[4][16];      // (to 16): their indexes and Al
uint    e_blame, e_bdsy;   // (decode_scan()) a scan before whose data decoded from damage
                           // from block e_bdsy (rs_refcause()), else ~0u
uint    e_dfl;             // (decode_scan()) rs_acdsy()'s: a gap from e_dsy resumes at
                           // block e_dfl or after, else 0
uint    e_left;            // (decode_scan()) e_dsy a progressive scan's guess (rs_acdsy(), rs_refcause())
uint    f_noleft;          // (compressing) no such guesses: the image as it is
uint    e_dsy;             // (decode_scan(), its data ran out) rs_desync()'s MCU, else ~0u
uint    e_gst;             // (decode_scan(), not ok) rs_gstart()'s MCU, else ~0u

// (pjpg) A scan the input's end cuts short (f_cut, capturing a Huffman
// scan): decode_scan() keeps the MCUs whose bits are all there (e_cut_mcus)
// and undoes the one that took fill_bit_buffer()'s zero padding for data;
// the writer regenerates those MCUs, and the codec keeps the bytes from the
// last whole one to the end as the scan's tail.
uint f_cut;
uint e_cut, e_cut_mcus;
qword e_bad_at;     // (jls.inc) where a JPEG-LS scan's data went bad

// the current MCU's blocks as they were before this scan decoded it: a
// sequential scan and a first scan found its coefficients zero, a
// refinement scan their bit Al clear (T.81 G.1.2); a lossless scan its
// samples
void cap_undo_mcu( void ) {
  uint blkn,k;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    short* b = cblk[blkn];
    if( sof_lossless ) { *b = 0; continue; }
    if( progressive_mode==0 ) { bzero( b, 64 ); continue; }
    if( Ss==0 ) { b[0] = Ah==0 ? short(0) : short( b[0] & ~(1<<Al) ); continue; }
    for( k=uint(Ss); (k<=uint(Se)) && (k<64); k++ ) {
      short& v = b[ jpeg_natural_order[k] ];
      if( Ah==0 ) v = 0;
      else { int a = (v<0 ? -v : v) & ~(1<<Al); v = short( v<0 ? -a : a ); }
    }
  }
}
pj_span* spans;
uint     n_spans, spans_cap;

void slog_push( uint v ) {
  if( slog_n>=slog_cap ) {
    uint nc = slog_cap ? slog_cap*2 : 4096;
    byte* p = (byte*)realloc( slog, nc );
    if( p==0 ) { slog_bad = 1; return; }
    slog = p; slog_cap = nc;
  }
  slog[slog_n++] = byte(v);
}

pj_span* span_add( void ) {
  if( n_spans>=spans_cap ) {
    uint nc = spans_cap ? spans_cap*2 : 64;
    pj_span* p = (pj_span*)realloc( spans, sizeof(pj_span)*nc );
    if( p==0 ) return 0;
    spans = p; spans_cap = nc;
  }
  pj_span* s = &spans[n_spans++];
  bzero( *s );
  return s;
}

void cap_free( void ) {
  uint c;
  if( !cap_own ) return;             // someone else's planes stay
  for( c=0; c<4; c++ ) {
    if( cap_own && cpl[c] ) free( cpl[c] );
    cpl[c] = 0; cpw[c] = 0; cph[c] = 0;
  }
  cap_own = 0;
}

// the frame's MCU grid and the planes' sizes (0: none possible)
uint cap_geometry( void ) {
  uint c; qword tot = 0;
  if( (num_components<1) || (num_components>4) ) return 0;
  if( (max_h_samp_factor<1) || (max_v_samp_factor<1) ) return 0;
  cap_mcux = uint( jdiv_round_up( int(image_width),  max_h_samp_factor*du_side() ) );
  cap_mcuy = uint( jdiv_round_up( int(image_height), max_v_samp_factor*du_side() ) );
  for( c=0; c<uint(num_components); c++ ) {
    cpw[c] = cap_mcux * uint(comp_info[c].h_samp_factor);
    cph[c] = cap_mcuy * uint(comp_info[c].v_samp_factor);
    tot += qword(cpw[c]) * cph[c];
  }
  return (tot>0) && (tot<=qword(sof_lossless ? CAP_MAX_SAMPLES : CAP_MAX_BLOCKS));
}

uint cap_alloc( void ) {
  uint c;
  cap_free();
  if( !cap_geometry() ) return 0;
  for( c=0; c<uint(num_components); c++ ) {
    cpl[c] = (short*)calloc( size_t(cpw[c])*cph[c], 2*du_area() );
    if( cpl[c]==0 ) { cap_own = 1; cap_free(); pjpg_fw::mem_short_ = true; return 0; }
  }
  cap_own = 1;
  return 1;
}

// before the scan's first MCU: the planes, where each MCU block lies
uint cap_scan_begin( void ) {
  uint ci,c,h,v,n;
  if( cpl[0]==0 && !cap_alloc() ) {
    pjpg_warn( "image too large to capture" );
    return 0;
  }
  n = 0;
  for( ci=0; ci<uint(comps_in_scan); ci++ ) {
    c = cs_cmp[ci];
    if( c>=4 || cpl[c]==0 ) return 0;
    if( comps_in_scan==1 ) { cap_c[0] = byte(c); cap_bx[0] = 0; cap_by[0] = 0; n = 1; break; }
    for( v=0; v<uint(comp_info[c].v_samp_factor); v++ )
      for( h=0; h<uint(comp_info[c].h_samp_factor); h++ ) {
        if( n>=10 ) return 0;
        cap_c[n] = byte(c); cap_bx[n] = byte(h); cap_by[n] = byte(v); n++;
      }
  }
  return n==uint(blocks_in_MCU);
}

void cap_mcu_at( uint row, uint col ) {
  uint blkn,c,x,y;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    c = cap_c[blkn];
    if( comps_in_scan==1 ) { x = col; y = row; }
    else {
      x = col*uint(comp_info[c].h_samp_factor) + cap_bx[blkn];
      y = row*uint(comp_info[c].v_samp_factor) + cap_by[blkn];
    }
    cblk[blkn] = ( (x<cpw[c]) && (y<cph[c]) ) ? cpl[c] + (size_t(y)*cpw[c]+x)*du_area() : cap_junk;
  }
}

// the padding bits of the byte being read: the bits of it the scan left
void cap_pad( void ) {
  int n = e_bits & 7;
  slog_push( n ? uint( (e_buf >> (e_bits-n)) & uint((1<<n)-1) ) : 0 );
}

// (pjpg, version 81) which ways of ending a block's run of zeros a block
// with its last nonzero coefficient at zigzag last (0: none), t ZRLs after
// it and an EOB (eob) or not fits: bit 0 libjpeg's (an EOB, no ZRL), bit 1
// a ZRL each 16 zeros and an EOB for any left (t z/16), bit 2 a ZRL each 16
// zeros another follows and an EOB (t (z-1)/16), z 63 - last the zeros
static uint zr_fits( int last, int t, int eob ) {
  int z = 63 - last;
  uint m = 0;
  if( z<0 ) return 0;
  if( t==0 && eob==(z>0) ) m |= 1;
  if( t==(z>>4) && eob==((z&15)!=0) ) m |= 2;
  if( t==(z ? (z-1)>>4 : 0) && eob==(z>0) ) m |= 4;
  return m;
}

// (version 81) the ways the last MCU's blocks cleared from e_zr: their first
// MCU m; or (m ~0u) that MCU undone, the ways back
void zr_mark( uint m ) {
  uint d = e_zr0 & ~e_zr;
  for( uint i=0; i<3; i++ ) if( (d>>i) & 1 ) e_zrm[i] = m;
  if( m==~0u ) e_zr = e_zr0;
}
// the scan's way of ending its blocks' zeros (pj_span's zm): the one its
// blocks follow longest, from its first, libjpeg's before the others at a
// tie (a way all of them follow; a damaged scan's blocks after the damage,
// decoded from it, follow none in particular)
uint zr_pick( void ) {
  uint b = 0;
  for( uint i=1; i<3; i++ ) if( e_zrm[i] > e_zrm[b] ) b = i;
  return b;
}

// jdhuff.c decode_mcu; (version 81) e_zr kept: the ways (zr_fits()) every
// block so far ended
uint cap_mcu_seq( void ) {
  uint blkn, zr = e_zr;
  int  s,k,r,last,t,eob;
  e_zr0 = zr;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    uint ci = uint(MCU_membership[blkn]);
    short* b = cblk[blkn];
    bzero( b, 64 );
    s = huff_decode( *dc_cur[blkn] );
    if( s ) { r = int(get_bits(s)); s = HUFF_EXTEND(r,s); }
    s += last_dc_val[ci];
    last_dc_val[ci] = s;
    b[0] = short(s);
    for( last=0, t=0, eob=0, k=1; k<64; k++ ) {
      s = huff_decode( *ac_cur[blkn] );
      r = s>>4; s &= 15;
      if( s ) {
        k += r;
        r = int(get_bits(s)); s = HUFF_EXTEND(r,s);
        b[ jpeg_natural_order[k] ] = short(s);
        last = k; t = 0;
      } else {
        if( r!=15 ) { eob = 1; break; }
        k += 15; t++;
      }
    }
    if( zr ) zr &= zr_fits( last, t, eob );
    e_blocks++;
  }
  e_zr = zr;
  return 1;
}

// ---- (pjpg) lossless scans (T.81 annex H; libjpeg-turbo's jdlhuff.c) -----
// A data unit is a sample: its table (the DC ones) codes the difference
// between the sample and its prediction, symbol 16 32768 with no bits. The
// capture keeps the differences modulo 2^16 in the planes, a short a sample,
// and at the scan's end makes them the samples (cap_ll_undiff()); the
// writer takes the differences from the samples again (enc_scan_ll()).

// libjpeg-turbo's decode_mcus, one MCU
uint dec_mcu_ll( void ) {
  uint blkn;
  int  s;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    s = huff_decode( *dc_cur[blkn] );
    if( s && (s<16) ) (void)get_bits(s);
    e_blocks++;
  }
  return 1;
}
uint cap_mcu_ll( void ) {
  uint blkn;
  int  s,r;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    s = huff_decode( *dc_cur[blkn] );
    if( s==16 ) s = 32768;
    else if( s ) { r = int(get_bits(s)); s = HUFF_EXTEND(r,s); }
    *cblk[blkn] = short( s & 0xFFFF );
    e_blocks++;
  }
  return 1;
}

// T.81 H.1.2.1 (libjpeg-turbo's jdlossls.c): the prediction of sample
// (x, y) of a plane w samples across. In the first row of a scan or of a
// restart interval (first) the sample to the left, the first one's
// 2^(P-Pt-1); in the first column the one above; else predictor sel of
// Ra (left), Rb (above), Rc (above left).
static int ll_pred( const word* p, size_t w, uint x, uint y, uint first, uint sel, int prec, int pt ) {
  const word* r = p + size_t(y)*w + x;
  int ra, rb, rc;
  if( first ) return x ? int(r[-1]) : 1 << (prec - pt - 1);
  if( x==0 ) return int(*(r - w));
  ra = r[-1]; rb = *(r - w); rc = *(r - w - 1);
  switch( sel ) {
  case 1: return ra;
  case 2: return rb;
  case 3: return rc;
  case 4: return ra + rb - rc;
  case 5: return ra + ((rb - rc) >> 1);
  case 6: return rb + ((ra - rc) >> 1);
  default: return (ra + rb) >> 1;
  }
}
// the samples across and the rows the scan codes of component c (in an
// interleaved scan its MCUs' H x V each, dummy ones at the edges too)
void ll_extent( uint c, uint& w, uint& h ) {
  w = MCUs_per_row; h = MCU_rows_in_scan;
  if( comps_in_scan>1 ) { w *= uint(comp_info[c].h_samp_factor); h *= uint(comp_info[c].v_samp_factor); }
}
// whether row y of component c starts its prediction afresh: the scan's
// first, or a restart interval's (whole MCU rows: V rows of c each in an
// interleaved scan)
uint ll_first( uint c, uint y ) {
  uint rr = restart_interval ? uint(restart_interval) / MCUs_per_row : 0;
  if( comps_in_scan>1 ) rr *= uint(comp_info[c].v_samp_factor);
  return (y==0) || (rr && (y % rr==0));
}
// the samples of row y of component c a scan cut after k MCUs reached
// (as coro.inc's JInfo::ll_reach())
uint ll_reach( uint c, uint y, uint k ) {
  uint w,h,H,V,r,full;
  ll_extent( c, w, h );
  H = comps_in_scan>1 ? uint(comp_info[c].h_samp_factor) : 1;
  V = comps_in_scan>1 ? uint(comp_info[c].v_samp_factor) : 1;
  r = y / V; full = k / MCUs_per_row;
  return r<full ? w : r>full ? 0 : (k % MCUs_per_row)*H;
}
// the scan's differences, captured, made samples (a cut scan's, those of
// its whole MCUs: the samples their predictions use are of those too)
void cap_ll_undiff( void ) {
  uint ci,c,w,h,x,y,first,xe;
  for( ci=0; ci<uint(comps_in_scan); ci++ ) {
    c = cs_cmp[ci];
    if( (c>=4) || (cpl[c]==0) ) continue;
    ll_extent( c, w, h );
    if( (w>cpw[c]) || (h>cph[c]) ) continue;
    word* p = (word*)cpl[c];
    for( y=0; y<h; y++ ) {
      first = ll_first( c, y );
      word* r = p + size_t(y)*cpw[c];
      xe = e_cut ? ll_reach( c, y, e_cut_mcus ) : w;
      for( x=0; x<xe; x++ ) r[x] = word( r[x] + ll_pred( p, cpw[c], x, y, first, Ss, data_precision, Al ) );
    }
  }
}

// jdphuff.c decode_mcu_DC_first
uint cap_mcu_dc_first( void ) {
  uint blkn;
  int  s,r;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    uint ci = uint(MCU_membership[blkn]);
    s = huff_decode( *dc_cur[blkn] );
    if( s ) { r = int(get_bits(s)); s = HUFF_EXTEND(r,s); }
    s += last_dc_val[ci];
    last_dc_val[ci] = s;
    cblk[blkn][0] = short( s << Al );
    e_blocks++;
  }
  return 1;
}

// jdphuff.c decode_mcu_DC_refine
uint cap_mcu_dc_refine( void ) {
  uint blkn;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    if( get_bits(1) ) cblk[blkn][0] = short( cblk[blkn][0] | (1<<Al) );
    e_blocks++;
  }
  return 1;
}

// jdphuff.c decode_mcu_AC_first
uint cap_mcu_ac_first( void ) {
  int s,k,r;
  short* b = cblk[0];
  if( EOBRUN>0 ) { EOBRUN--; slog_push( EOBRUN==0 ); e_blocks++; return 1; }
  for( k=int(Ss); k<=int(Se); k++ ) {
    s = huff_decode( *ac_cur[0] );
    r = s>>4; s &= 15;
    if( s ) {
      k += r;
      r = int(get_bits(s)); s = HUFF_EXTEND(r,s);
      b[ jpeg_natural_order[k] ] = short( s << Al );
    } else {
      if( r==15 ) k += 15;
      else {
        EOBRUN = 1u<<r;
        if( r ) EOBRUN += get_bits(r);
        EOBRUN--;
        slog_push( EOBRUN==0 );
        break;
      }
    }
  }
  e_blocks++;
  return 1;
}

// jdphuff.c decode_mcu_AC_refine
uint cap_mcu_ac_refine( void ) {
  int s,k,r,p1,m1;
  short* b = cblk[0];
  short* t;
  p1 = 1<<Al; m1 = -p1;
  k = int(Ss);
  if( EOBRUN==0 ) {
    for( ; k<=int(Se); k++ ) {
      s = huff_decode( *ac_cur[0] );
      r = s>>4; s &= 15;
      if( s ) {
        s = get_bits(1) ? p1 : m1;
      } else {
        if( r!=15 ) {
          EOBRUN = 1u<<r;
          if( r ) EOBRUN += get_bits(r);
          break;
        }
      }
      do {
        t = &b[ jpeg_natural_order[k] ];
        if( *t!=0 ) {
          if( get_bits(1) )
            if( (*t & p1)==0 ) *t = short( *t>=0 ? *t+p1 : *t+m1 );
        } else {
          if( --r<0 ) break;
        }
        k++;
      } while( k<=int(Se) );
      if( s ) b[ jpeg_natural_order[k] ] = short(s);
    }
  }
  if( EOBRUN>0 ) {
    for( ; k<=int(Se); k++ ) {
      t = &b[ jpeg_natural_order[k] ];
      if( *t!=0 )
        if( get_bits(1) )
          if( (*t & p1)==0 ) *t = short( *t>=0 ? *t+p1 : *t+m1 );
    }
    EOBRUN--;
    slog_push( EOBRUN==0 );
  }
  e_blocks++;
  return 1;
}

// ---- (pjpg) the arithmetic decoders, capturing --------------------------------
// jdarith.c's decode_mcu*, the coefficients stored as libjpeg stores them;
// an arithmetic scan logs nothing (its encoder has no choices to make).

// jdarith.c decode_mcu
uint cap_ar_mcu_seq( void ) {
  uint blkn,ci,tbl; int k; byte* st;
  if( ar_dead ) return 1;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    short* b = cblk[blkn];
    bzero( b, 64 );
    ci = uint(MCU_membership[blkn]);
    tbl = uint(comp_info[cs_cmp[ci]].dc_tbl_no) & 15;
    if( !ar_decode_dc(ci,tbl) ) return 1;
    b[0] = short( ar_last_dc[ci] );
    tbl = uint(comp_info[cs_cmp[ci]].ac_tbl_no) & 15;
    for( k=1; k<64; k++ ) {
      st = ar_ac_stats[tbl] + 3*(k-1);
      if( arith_decode(st) ) break;
      while( arith_decode(st+1)==0 ) {
        st += 3; k++;
        if( k>=64 ) { ar_dead=1; return 1; }
      }
      if( !ar_decode_ac_val(tbl,st,k) ) return 1;
      b[ jpeg_natural_order[k] ] = short( ar_v );
    }
    e_blocks++;
  }
  return 1;
}

// jdarith.c decode_mcu_DC_first
uint cap_ar_mcu_dc_first( void ) {
  uint blkn,ci,tbl;
  if( ar_dead ) return 1;
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    ci = uint(MCU_membership[blkn]);
    tbl = uint(comp_info[cs_cmp[ci]].dc_tbl_no) & 15;
    if( !ar_decode_dc(ci,tbl) ) return 1;
    cblk[blkn][0] = short( ar_last_dc[ci] * (1<<Al) );
    e_blocks++;
  }
  return 1;
}

// jdarith.c decode_mcu_DC_refine
uint cap_ar_mcu_dc_refine( void ) {
  uint blkn; byte st[4];
  for( blkn=0; blkn<uint(blocks_in_MCU); blkn++ ) {
    st[0] = 0;
    if( arith_decode(st) ) cblk[blkn][0] = short( cblk[blkn][0] | (1<<Al) );
    e_blocks++;
  }
  return 1;
}

// jdarith.c decode_mcu_AC_first
uint cap_ar_mcu_ac_first( void ) {
  uint tbl; int k; byte* st;
  short* b = cblk[0];
  if( ar_dead ) { e_blocks++; return 1; }
  tbl = uint(comp_info[cs_cmp[0]].ac_tbl_no) & 15;
  for( k=int(Ss); k<=int(Se); k++ ) {
    st = ar_ac_stats[tbl] + 3*(k-1);
    if( arith_decode(st) ) break;
    while( arith_decode(st+1)==0 ) {
      st += 3; k++;
      if( k > int(Se) ) { ar_dead=1; e_blocks++; return 1; }
    }
    if( !ar_decode_ac_val(tbl,st,k) ) { e_blocks++; return 1; }
    b[ jpeg_natural_order[k] ] = short( ar_v * (1<<Al) );
  }
  e_blocks++;
  return 1;
}

// jdarith.c decode_mcu_AC_refine
uint cap_ar_mcu_ac_refine( void ) {
  uint tbl; int k,kex,p1,m1; byte* st;
  short* b = cblk[0];
  short* t;
  if( ar_dead ) { e_blocks++; return 1; }
  tbl = uint(comp_info[cs_cmp[0]].ac_tbl_no) & 15;
  p1 = 1<<Al; m1 = -p1;
  for( kex=int(Se); kex>0; kex-- ) if( b[ jpeg_natural_order[kex] ] ) break;
  for( k=int(Ss); k<=int(Se); k++ ) {
    st = ar_ac_stats[tbl] + 3*(k-1);
    if( k>kex ) if( arith_decode(st) ) break;
    while(1) {
      t = &b[ jpeg_natural_order[k] ];
      if( *t ) {                                        // previously nonzero
        if( arith_decode(st+2) ) *t = short( *t<0 ? *t+m1 : *t+p1 );
        break;
      }
      if( arith_decode(st+1) ) {                        // newly nonzero
        ar_ac_stats[tbl][245] = 0;
        *t = short( arith_decode( ar_ac_stats[tbl] + 245 ) ? m1 : p1 );
        break;
      }
      st += 3; k++;
      if( k > int(Se) ) { ar_dead=1; e_blocks++; return 1; }
    }
  }
  e_blocks++;
  return 1;
}

#include "jwrite.inc"
#include "jls.inc"
