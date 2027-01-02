struct pjpg;
struct pjpg0 : cinfo {
  void* state;
  uint A,B,C,D;
  uint coro2_c;
  uint coro2_hl;
  uint tag_id;
  uint l_tag;
  uint f_SOS;
  qword seg_pos;
  uint seg_payload;
  qword tag_at( void ) { return seg_pos + 4 + qword(seg_payload - l_tag); }
  uint c_tag[256];
  pjpg* sub;
  uint sub_active;
  uint n_thumb;
  struct seg_rec {
    qword pos;
    qword th_pos;
    qword th_fix;
    uint th_len;
    uint len;
    uint marker;
  };
  seg_rec* segs;
  uint n_segs, segs_cap;
  uint f_segs;
  uint f_segs_lost;
  void seg_add( uint m ) {
    seg_rec* q;
    if( n_segs>=segs_cap ) {
      q = (seg_rec*)realloc( segs, size_t(segs_cap+16)*2*sizeof(seg_rec) );
      if( q==0 ) { f_segs_lost = 1; return; }
      segs = q; segs_cap = (segs_cap+16)*2;
    }
    q = &segs[n_segs++];
    q->pos = seg_pos; q->len = seg_payload; q->marker = m;
    q->th_pos = 0; q->th_fix = 0; q->th_len = 0;
    if( (m==M_APP1) && f_exif_thumb ) { q->th_pos = thumbAt; q->th_fix = lenTagAt; q->th_len = thumbLen; }
  }
  byte sub_buf[4096];
  uint sub_n;
  uint sub_begin( const char* what, uint nbytes );
  void sub_flush( void );
  void sub_end( void );
  void sub_feed( uint c ) {
    sub_buf[sub_n++] = byte(c);
    if( sub_n >= uint(DIM(sub_buf)) ) sub_flush();
  }
  void thumb_byte( uint c ) { if( sub_active ) sub_feed(c); }
  uint level;
  uint f_quiet;
  uint f_stop_at_eoi;
  uint f_bail_on_err;
  uint f_check_scans;
  uint f_stop_at_soi2;
  uint f_stray_soi;
  uint err_code;
  uint fatal_code;
  const char* err_msg;
  uint n_err;
  uint n_warn;
  uint n_nonconf;
  uint sof_prog, sof_arith, sof_lossless, sof_diff, sof_hier;
  uint sof_ls;
  uint ls_maxval, ls_t1, ls_t2, ls_t3, ls_reset, lse_id;
  uint ls_wxy, ls_x, ls_y, ls_v;
  void pjpg0_init( void ) {
    bzero(c_tag);
    err_code = 0; fatal_code = 0; err_msg = 0; n_err = 0; n_warn = 0; n_nonconf = 0;
    sof_prog = sof_arith = sof_lossless = sof_diff = sof_hier = sof_ls = 0;
    sub_active = 0; sub_n = 0; n_thumb = 0;
    n_segs = 0; f_segs_lost = 0;
    seg_pos = 0; seg_payload = 0;
    f_exif_thumb = 0; thumbAt = 0; lenTagAt = 0;
    f_dnl = 0;
  }
  void coro2_init( void ) {
    state=0;
  }
  int coro2_process( void ) {
    do_process();
    return state!=0;
  }
  void pjpg_err( uint code, const char* msg ) {
    n_err++;
    if( err_code==0 ) { err_code=code; err_msg=msg; }
    if( (fatal_code==0) && (code!=E_BADEXIF) ) fatal_code=code;
    pf( "ERROR [tag %02X]: %s\n", tag_id, msg );
  }
  uint fatal_for_decoding( void ) { return fatal_code; }
  byte pr( uint c ) { return ((c>=0x20) && (c<=0x7E)) ? byte(c) : byte('.'); }
  __attribute__((format(printf,2,3)))
  void pf( const char* fmt, ... ) {
    uint k;
    if( f_quiet ) return;
    for( k=0; k<level; k++ ) printf( "    " );
    va_list ap; va_start( ap, fmt ); vprintf( fmt, ap ); va_end( ap );
  }
  void pjpg_warn( const char* msg ) {
    n_warn++;
    pf( "Warning [tag %02X]: %s\n", tag_id, msg );
  }
  void do_process( void ) {
    switch( tag_id ) {
    case 0: break;
    case M_DRI: pa_DRI(); break;
    case M_DHT: pa_DHT(); break;
    case M_DQT: pa_DQT(); break;
    case M_DAC: pa_DAC(); break;
    case M_DNL: pa_DNL(); break;
    case M_EXP: pa_EXP(); break;
    case M_COM: pa_COM(); break;
    case M_SOS: pa_SOS(); break;
    case M_APP0: pa_APP0(); break;
    case M_APP1: pa_APP1(); break;
    case M_APP2: case M_APP3: case M_APP4: case M_APP5:
    case M_APP6: case M_APP7: case M_APP8: case M_APP9:
    case M_APP10:case M_APP11:case M_APP12:case M_APP13:
    case M_APP14:case M_APP15: pa_APPn(); break;
    case M_SOF0: case M_SOF1: case M_SOF2: case M_SOF3:
    case M_SOF5: case M_SOF6: case M_SOF7:
    case M_SOF9: case M_SOF10: case M_SOF11:
    case M_SOF13: case M_SOF14: case M_SOF15:
    case M_DHP:
      sof_hier = (tag_id==M_DHP);
      sof_arith = !sof_hier && ((tag_id&8)!=0);
      sof_diff = !sof_hier && ((tag_id&4)!=0);
      sof_prog = !sof_hier && ((tag_id&3)==2);
      sof_lossless = !sof_hier && ((tag_id&3)==3);
      sof_ls = 0;
      pa_SOF();
      break;
    case M_SOF55:
      sof_hier = sof_arith = sof_diff = sof_prog = 0;
      sof_lossless = sof_ls = 1;
      pa_SOF();
      break;
    case M_LSE: pa_LSE(); break;
    }
    c_tag[byte(tag_id)] += (state==0);
  }
  const char* sof_name( void ) {
    if( sof_hier ) return "Define Hierarchical Progression";
    if( sof_ls ) return "JPEG-LS frame";
    if( sof_lossless ) return sof_diff ? "Differential lossless frame" : "Lossless frame";
    if( sof_prog ) return sof_diff ? "Differential progressive frame" : "Progressive frame";
    return sof_diff ? "Differential sequential frame" : "Sequential frame";
  }
byte d[16];
uint i;
uint f_RGB;
uint f_thumbjpg0;
short xs,ys;
void pa_APP0( void ) { if_e1( state!=0 ) goto *state;

  f_RGB = 0;
  bzero( d );
  if( l_tag<2 ) { pjpg_warn( "APP0 segment too short for a signature" ); goto coro_done; }
state=&&m1;return; m1:   d[0] = coro2_c;
state=&&m2;return; m2:   d[1] = coro2_c;
  d[2] = ' ';
  d[3] = ' ';
  if( (d[0]=='J') && (d[1]=='F') ) {
    if( l_tag<3 ) { pjpg_warn( "truncated APP0 signature" ); goto coro_done; }
state=&&m3;return; m3:     d[2] = coro2_c;
state=&&m4;return; m4:     d[3] = coro2_c;
state=&&m5;return; m5:     d[4] = coro2_c;
  }
  pf( "APP0: %c%c%c%c\n", pr(d[0]),pr(d[1]),pr(d[2]),pr(d[3]) );
  if( (d[2]=='I') && (d[3]=='F') && (d[4]==0) ) {
    if( l_tag<7 ) { pjpg_warn( "truncated JFIF APP0 header" ); goto coro_done; }
    saw_JFIF_marker = 1;
state=&&m6;return; m6:     JFIF_major_version = coro2_c;
state=&&m7;return; m7:     JFIF_minor_version = coro2_c;
state=&&m8;return; m8:     density_unit = coro2_c;
state=&&m9;return; m9: A=coro2_c;
state=&&m10;return; m10: B=coro2_c;
    X_density = ((A<<8)|B);
state=&&m11;return; m11: A=coro2_c;
state=&&m12;return; m12: B=coro2_c;
    Y_density = ((A<<8)|B);
    pf( "JFIF APP0 marker: version %d.%02d, density %dx%d  unit=%d\n", JFIF_major_version, JFIF_minor_version, X_density, Y_density, density_unit );
    if( density_unit>2 ) pjpg_warn( "JFIF density unit is not 0, 1 or 2" );
    f_RGB = 1;
  }
  if( (d[2]=='X') && (d[3]=='X') && (d[4]==0) ) {
    if( l_tag<1 ) { pjpg_warn( "truncated JFXX APP0 header" ); goto coro_done; }
state=&&m13;return; m13:     d[5] = coro2_c;
    switch( d[5] ) {
    case 0x10:
      pf( "JFXX APP0 marker: JPEG-compressed thumbnail image\n" );
      f_thumbjpg0 = sub_begin( "JFXX thumbnail", l_tag );
      while( l_tag>0 ) {
state=&&m14;return; m14:         thumb_byte( coro2_c );
      }
      if( f_thumbjpg0 ) sub_end();
      break;
    case 0x11: pf( "JFXX APP0 marker: palette thumbnail image\n" ); break;
    case 0x13: pf( "JFXX APP0 marker: RGB thumbnail image\n" ); f_RGB=1; break;
    default: pf( "JFXX APP0 marker: type 0x%02x\n", d[5] ); break;
    }
  }
  if( f_RGB ) {
    if( l_tag<2 ) { pjpg_warn( "truncated APP0 thumbnail dimensions" ); goto coro_done; }
state=&&m15;return; m15:     xs = coro2_c;
state=&&m16;return; m16:     ys = coro2_c;
    pf( "    with %d x %d thumbnail image\n", xs, ys );
    if( l_tag != uint(xs*ys*3) )
      pf( "Warning: thumbnail image size does not match; xs*ys*3=%i l_tag=%i\n", xs*ys*3, l_tag );
  }
  coro_done: state=0;
}
uint f_LE,pos,len;
uint tagMark,ofs1st, n_entries,tagnum,format,d_elem,d_ofs,nextofs;
uint thumbOfs,thumbLen,thumbTyp;
qword lenTagAt;
qword thumbAt;
qword tiffAt;
uint f_exif_thumb;
uint max_entries;
uint f_thumbjpg;
void pa_APP1( void ) { if_e1( state!=0 ) goto *state;

  thumbOfs = 0; thumbLen = 0; thumbTyp = 10;
  lenTagAt = 0; thumbAt = 0; f_exif_thumb = 0;
  bzero( d );
  if( l_tag<2 ) { pjpg_warn( "APP1 segment too short for a signature" ); goto coro_done; }
state=&&m17;return; m17:   d[0] = coro2_c;
state=&&m18;return; m18:   d[1] = coro2_c;
  d[2] = ' ';
  d[3] = ' ';
  if( (d[0]=='E') && (d[1]=='x') ) {
    if( l_tag<4 ) { pjpg_warn( "truncated Exif signature" ); goto coro_done; }
state=&&m19;return; m19:     d[2] = coro2_c;
state=&&m20;return; m20:     d[3] = coro2_c;
state=&&m21;return; m21:     d[4] = coro2_c;
state=&&m22;return; m22:     d[5] = coro2_c;
  }
  pf( "APP1: %c%c%c%c\n", pr(d[0]),pr(d[1]),pr(d[2]),pr(d[3]) );
  if( (d[2]=='i') && (d[3]=='f') && (d[4]==0) && (d[5]==0) ) {
    pos = 0; len = l_tag; tiffAt = tag_at();
    if( len<8 ) { pjpg_err( E_BADEXIF, "Exif block shorter than a TIFF header" ); goto coro_done; }
state=&&m23;return; m23:     d[6] = coro2_c;
state=&&m24;return; m24:     d[7] = coro2_c;
    pos += 2;
    pf( "align: %c%c\n", pr(d[6]),pr(d[7]) );
    f_LE = (d[6]=='I');
    if( !((d[6]=='I') && (d[7]=='I')) && !((d[6]=='M') && (d[7]=='M')) ) {
      pjpg_warn( "TIFF byte-order mark is neither II nor MM" );
    }
state=&&m25;return; m25: A=coro2_c;
state=&&m26;return; m26: B=coro2_c;
    tagMark = ( (void)((A<<8)|B), pos+=2, (f_LE?(B<<8)|A:(A<<8)|B) );
state=&&m27;return; m27: A=coro2_c;
state=&&m28;return; m28: B=coro2_c;
state=&&m29;return; m29: C=coro2_c;
state=&&m30;return; m30: D=coro2_c;
    ofs1st = ( (void)((A<<24)|(B<<16)|(C<<8)|D), pos+=4, (f_LE?(D<<24)|(C<<16)|(B<<8)|A:(A<<24)|(B<<16)|(C<<8)|D) );
    pf( "tagMark=%X ofs1st=%X pos=%X len=%X\n", tagMark,ofs1st,pos,len );
    if( tagMark!=0x2A ) { pjpg_err( E_BADEXIF, "TIFF magic is not 42" ); goto coro_done; }
    while( (ofs1st>=pos) && (ofs1st<len) ) {
      for(; pos<ofs1st; pos++ ) {
state=&&m31;return; m31:         (void)coro2_c;
      }
      if( len-pos < 2 ) { pjpg_warn( "IFD entry count runs past the Exif block" ); break; }
state=&&m32;return; m32: A=coro2_c;
state=&&m33;return; m33: B=coro2_c;
      n_entries = ( (void)((A<<8)|B), pos+=2, (f_LE?(B<<8)|A:(A<<8)|B) );
      pf( "n_entries=%i\n", n_entries );
      max_entries = (len-pos)/12;
      if( n_entries > max_entries ) {
        pjpg_warn( "IFD declares more entries than the Exif block can hold" );
        n_entries = max_entries;
      }
      for( i=0; i<n_entries; i++ ) {
state=&&m34;return; m34: A=coro2_c;
state=&&m35;return; m35: B=coro2_c;
        tagnum = ( (void)((A<<8)|B), pos+=2, (f_LE?(B<<8)|A:(A<<8)|B) );
state=&&m36;return; m36: A=coro2_c;
state=&&m37;return; m37: B=coro2_c;
        format = ( (void)((A<<8)|B), pos+=2, (f_LE?(B<<8)|A:(A<<8)|B) );
state=&&m38;return; m38: A=coro2_c;
state=&&m39;return; m39: B=coro2_c;
state=&&m40;return; m40: C=coro2_c;
state=&&m41;return; m41: D=coro2_c;
        d_elem = ( (void)((A<<24)|(B<<16)|(C<<8)|D), pos+=4, (f_LE?(D<<24)|(C<<16)|(B<<8)|A:(A<<24)|(B<<16)|(C<<8)|D) );
state=&&m42;return; m42: A=coro2_c;
state=&&m43;return; m43: B=coro2_c;
state=&&m44;return; m44: C=coro2_c;
state=&&m45;return; m45: D=coro2_c;
        d_ofs = ( (void)((A<<24)|(B<<16)|(C<<8)|D), pos+=4, (f_LE?(D<<24)|(C<<16)|(B<<8)|A:(A<<24)|(B<<16)|(C<<8)|D) );
        pf( "%04X/%04X: %04X %04X %04X %04X\n", pos,len, tagnum,format,d_elem,d_ofs );
        switch( tagnum ) {
        case 0x0103: thumbTyp = f_LE ? word(d_ofs) : d_ofs>>16; break;
        case 0x0111: case 0x0201: thumbOfs = d_ofs; break;
        case 0x0117: case 0x0202: thumbLen = d_ofs; lenTagAt = tag_at()-4; break;
        }
      }
      if( len-pos < 4 ) { pjpg_warn( "IFD chain pointer runs past the Exif block" ); break; }
state=&&m46;return; m46: A=coro2_c;
state=&&m47;return; m47: B=coro2_c;
state=&&m48;return; m48: C=coro2_c;
state=&&m49;return; m49: D=coro2_c;
      nextofs = ( (void)((A<<24)|(B<<16)|(C<<8)|D), pos+=4, (f_LE?(D<<24)|(C<<16)|(B<<8)|A:(A<<24)|(B<<16)|(C<<8)|D) );
      pf( "nextofs=%X; pos=%04X/%04X\n", nextofs, pos,len );
      if( (nextofs!=0) && (nextofs<pos) ) { pjpg_warn( "IFD chain points backwards" ); break; }
      ofs1st=nextofs;
    }
    pf( "thumbOfs=%X thumbLen=%X thumbTyp=%i; pos=%04X/%04X\n", thumbOfs,thumbLen,thumbTyp, pos,len );
    if( (thumbLen>0) && (thumbOfs>0) && lenTagAt ) {
      thumbAt = tiffAt + thumbOfs; f_exif_thumb = 1;
    }
    if( (thumbLen>0) && (thumbOfs>=pos) && (thumbOfs<=len) && (thumbLen<=len-thumbOfs) ) {
      for(; pos<thumbOfs; pos++ ) {
state=&&m50;return; m50:         (void)coro2_c;
      }
      f_thumbjpg = (thumbTyp==6) ? sub_begin( "Exif thumbnail", thumbLen ) : 0;
      for( i=0; i<thumbLen; i++,pos++ ) {
state=&&m51;return; m51:         thumb_byte( coro2_c );
      }
      if( f_thumbjpg ) sub_end();
    }
    pf( "exif_done; pos=%04X/%04X\n", pos,len );
  }
  coro_done: state=0;
}
byte sig[24];
uint siglen;
uint icc_seq, icc_num;
uint adobe_ver, adobe_f0, adobe_f1;
void pa_APPn( void ) { if_e1( state!=0 ) goto *state;

  if( tag_id==M_APP14 ) {
    if( l_tag<5 ) { pjpg_warn( "APP14 too short for a signature" ); goto coro_done; }
    for( siglen=0; siglen<5; siglen++ ) {
state=&&m52;return; m52:       sig[siglen] = coro2_c;
    }
    for( siglen=0; siglen<5; siglen++ ) sig[siglen] = pr(sig[siglen]);
    sig[5] = 0;
    pf( "APP14: %s\n", (char*)sig );
    if( (sig[0]=='A') && (sig[1]=='d') && (sig[2]=='o') && (sig[3]=='b') && (sig[4]=='e') ) {
      if( l_tag<7 ) { pjpg_warn( "truncated Adobe APP14 header" ); goto coro_done; }
state=&&m53;return; m53: A=coro2_c;
state=&&m54;return; m54: B=coro2_c;
      adobe_ver = ((A<<8)|B);
state=&&m55;return; m55: A=coro2_c;
state=&&m56;return; m56: B=coro2_c;
      adobe_f0 = ((A<<8)|B);
state=&&m57;return; m57: A=coro2_c;
state=&&m58;return; m58: B=coro2_c;
      adobe_f1 = ((A<<8)|B);
state=&&m59;return; m59:       Adobe_transform = coro2_c;
      saw_Adobe_marker = 1;
      pf( "  Adobe marker: version %u, flags 0x%04X/0x%04X, transform %u\n",
              adobe_ver, adobe_f0, adobe_f1, Adobe_transform );
      if( Adobe_transform>2 ) pjpg_warn( "unknown Adobe colour transform" );
    }
    goto coro_done;
  }
  siglen = 0;
  while( l_tag>0 ) {
    if( siglen+1 >= uint(DIM(sig)) ) break;
state=&&m60;return; m60:     sig[siglen] = coro2_c;
    if( sig[siglen]==0 ) break;
    if( (sig[siglen]<0x20) || (sig[siglen]>0x7E) ) break;
    siglen++;
  }
  sig[siglen] = 0;
  pf( "APP%u: %s\n", tag_id-M_APP0, siglen ? (char*)sig : (char*)"(no signature)" );
  if( (tag_id==M_APP2) && (siglen==11) && (sig[0]=='I') && (sig[1]=='C') && (sig[2]=='C') ) {
    if( l_tag<2 ) { pjpg_warn( "truncated ICC_PROFILE header" ); goto coro_done; }
state=&&m61;return; m61:     icc_seq = coro2_c;
state=&&m62;return; m62:     icc_num = coro2_c;
    pf( "  ICC profile chunk %u of %u, %u bytes\n", icc_seq, icc_num, l_tag );
    if( (icc_seq<1) || (icc_num<1) || (icc_seq>icc_num) ) pjpg_warn( "ICC chunk numbering out of range" );
  }
  coro_done: state=0;
}
uint index;
uint count;
void pa_DHT( void ) { if_e1( state!=0 ) goto *state;

  while(1) {
    if( l_tag<17 ) {
      if( l_tag>0 ) pjpg_warn( "trailing bytes after the last Huffman table" );
      break;
    }
state=&&m63;return; m63:     index = coro2_c;
    pf( "Define Huffman Table 0x%02x\n", index );
    if( (index&15)>=4 ) { pjpg_err( E_BADDHT, "Huffman table index >= 4" ); goto coro_done; }
    if( (index>>4)>=2 ) { pjpg_err( E_BADDHT, "Huffman table class > 1" ); goto coro_done; }
    count = 0;
    for( i=0; i<=16; i++ ) {
      if( i>0 ) {
state=&&m64;return; m64:         ((index & 0x10) ? ac_huff_tbl_ptrs : dc_huff_tbl_ptrs)[index&15].bits[i] = coro2_c;
        count += ((index & 0x10) ? ac_huff_tbl_ptrs : dc_huff_tbl_ptrs)[index&15].bits[i];
      } else {
        ((index & 0x10) ? ac_huff_tbl_ptrs : dc_huff_tbl_ptrs)[index&15].bits[0] = 0;
      }
    }
    if( count > uint(DIM(((index & 0x10) ? ac_huff_tbl_ptrs : dc_huff_tbl_ptrs)[index&15].huffval)) ) { pjpg_err( E_BADDHT, "Huffman table declares more than 256 symbols" ); goto coro_done; }
    if( count > l_tag ) { pjpg_err( E_BADDHT, "Huffman table longer than its segment" ); goto coro_done; }
    for( i=0; i<count; i++ ) {
state=&&m65;return; m65:       ((index & 0x10) ? ac_huff_tbl_ptrs : dc_huff_tbl_ptrs)[index&15].huffval[i] = coro2_c;
    }
    ((index & 0x10) ? ac_huff_tbl_ptrs : dc_huff_tbl_ptrs)[index&15].sent_table = 1;
  }
  coro_done: state=0;
}
void pa_SOF( void ) { if_e1( state!=0 ) goto *state;

  if( l_tag<6 ) { pjpg_err( E_BADLEN, "SOF segment shorter than 6 bytes" ); goto coro_done; }
  progressive_mode = sof_prog;
  arith_code = sof_arith;
state=&&m66;return; m66:   data_precision = coro2_c;
state=&&m67;return; m67: A=coro2_c;
state=&&m68;return; m68: B=coro2_c;
  image_height = ((A<<8)|B);
state=&&m69;return; m69: A=coro2_c;
state=&&m70;return; m70: B=coro2_c;
  image_width = ((A<<8)|B);
state=&&m71;return; m71:   num_components = coro2_c;
  pf( "Start Of Frame 0x%02x: width=%u, height=%u, components=%d\n", tag_id, image_width, image_height, num_components );
  pf( "  %s, %d-bit%s\n", sof_name(), data_precision, sof_arith ? ", arithmetic" : ", Huffman" );
  if( num_components<1 ) { pjpg_err( E_BADSOF, "frame declares 0 components" ); goto coro_done; }
  if( l_tag < 3*uint(num_components) ) { pjpg_err( E_BADSOF, "frame header shorter than its component count" ); goto coro_done; }
  if( (image_width==0) && !sof_ls ) { pjpg_err( E_BADSOF, "frame width is 0" ); goto coro_done; }
  if( image_width==0 ) pjpg_warn( "JPEG-LS frame width is 0, expecting an LSE of id 4" );
  if( image_height==0 ) image_height = dnl_hint;
  if( image_height==0 ) { pjpg_warn( "frame height is 0, expecting DNL" ); }
  if( (data_precision<2) || (data_precision>16) ) { pjpg_err( E_BADSOF, "frame precision out of range" ); goto coro_done; }
  if( !sof_lossless && (data_precision!=8) && (data_precision!=12) ) {
    pjpg_warn( "DCT frame precision is neither 8 nor 12" );
    n_nonconf++;
  }
  if( sof_prog && (num_components>4) ) {
    pjpg_warn( "progressive frame with more than 4 components" );
    n_nonconf++;
  }
  max_h_samp_factor = 1; max_v_samp_factor = 1;
  for( i=0; i<uint(num_components); i++ ) {
    comp_info[i].component_index = i;
state=&&m72;return; m72:     comp_info[i].component_id = coro2_c;
state=&&m73;return; m73:     comp_info[i].h_samp_factor = (byte(coro2_hl=coro2_c)>>4);
    comp_info[i].v_samp_factor = (byte(coro2_hl&0xF));
state=&&m74;return; m74:     comp_info[i].quant_tbl_no = coro2_c;
    pf( "    Component %d: %dhx%dv q=%d\n", comp_info[i].component_id, comp_info[i].h_samp_factor, comp_info[i].v_samp_factor, comp_info[i].quant_tbl_no );
    if( (comp_info[i].h_samp_factor<1) || (comp_info[i].h_samp_factor>4) || (comp_info[i].v_samp_factor<1) || (comp_info[i].v_samp_factor>4) ) {
      pjpg_warn( "component sampling factor outside 1..4" );
      n_nonconf++;
    }
    if( comp_info[i].quant_tbl_no>=4 ) {
      pjpg_err( E_BADSOF, "component references quantisation table >= 4" ); goto coro_done;
    }
    if( comp_info[i].h_samp_factor>max_h_samp_factor ) max_h_samp_factor = comp_info[i].h_samp_factor;
    if( comp_info[i].v_samp_factor>max_v_samp_factor ) max_v_samp_factor = comp_info[i].v_samp_factor;
  }
  saw_SOF = 1;
  coro_done: state=0;
}
uint n;
uint prec;
uint tmp;
void pa_DQT( void ) { if_e1( state!=0 ) goto *state;

  while(1) {
    if( l_tag<1 ) break;
state=&&m75;return; m75:     prec = (byte(coro2_hl=coro2_c)>>4);
    n = (byte(coro2_hl&0xF));
    pf( "Define Quantization Table %d  precision %d\n", n, prec );
    if( n>=4 ) { pjpg_err( E_BADDQT, "quantisation table index >= 4" ); goto coro_done; }
    if( prec>1 ) { pjpg_err( E_BADDQT, "quantisation table precision > 1" ); goto coro_done; }
    if( l_tag < 64u*(1+prec) ) { pjpg_err( E_BADDQT, "quantisation table shorter than 64 coefficients" ); goto coro_done; }
    for( i=0; i<64; i++ ) {
      if( prec ) {
state=&&m76;return; m76: A=coro2_c;
state=&&m77;return; m77: B=coro2_c;
        tmp = ((A<<8)|B);
      } else {
state=&&m78;return; m78:         tmp = coro2_c;
      }
      quant_tbl[n].quantval[jpeg_natural_order[i]] = tmp;
    }
    quant_tbl[n].f_undef = 0;
  }
  coro_done: state=0;
}
uint dac_tc, dac_tb, dac_cs;
void pa_DAC( void ) { if_e1( state!=0 ) goto *state;

  while( l_tag>=2 ) {
state=&&m79;return; m79:     dac_tc = (byte(coro2_hl=coro2_c)>>4);
    dac_tb = (byte(coro2_hl&0xF));
state=&&m80;return; m80:     dac_cs = coro2_c;
    pf( "Define Arithmetic Conditioning: class=%u table=%u Cs=%u\n", dac_tc, dac_tb, dac_cs );
    if( dac_tc>1 ) { pjpg_err( E_BADDAC, "conditioning table class > 1" ); goto coro_done; }
    if( dac_tb>=4 ) pjpg_warn( "conditioning table index >= 4" );
    if( dac_tc==0 ) {
      if( (dac_cs&15) > (dac_cs>>4) ) { pjpg_warn( "DC conditioning L > U" ); n_nonconf++; }
      arith_dc_L[dac_tb] = dac_cs&15;
      arith_dc_U[dac_tb] = dac_cs>>4;
    } else {
      if( (dac_cs<1) || (dac_cs>63) ) pjpg_warn( "AC conditioning Kx outside 1..63" );
      arith_ac_K[dac_tb] = dac_cs;
    }
  }
  if( l_tag>0 ) pjpg_warn( "odd trailing byte in DAC segment" );
  coro_done: state=0;
}
uint ci;
uint cc;
uint f_found;
void pa_SOS( void ) { if_e1( state!=0 ) goto *state;

  f_SOS = 0;
  if( l_tag<4 ) { pjpg_err( E_BADLEN, "SOS segment shorter than 4 bytes" ); goto coro_done; }
state=&&m81;return; m81:   n = coro2_c;
  pf( "Start Of Scan: %d components; l_tag=%i\n", n, l_tag );
  if( (n<1) || (n>uint(DIM(cur_comp_info))) ) {
    pjpg_err( E_BADSOS, "scan declares 0 or more than 4 components" ); goto coro_done;
  }
  if( l_tag < 2*n+3 ) { pjpg_err( E_BADSOS, "scan header shorter than its component count" ); goto coro_done; }
  if( saw_SOF==0 ) { pjpg_err( E_BADSOS, "scan before any frame header" ); goto coro_done; }
  comps_in_scan = n;
  for( i=0; i<uint(comps_in_scan); i++ ) {
state=&&m82;return; m82:     cc = coro2_c;
    for( ci=0; ci<uint(num_components); ci++ ) {
      if( uint(comp_info[ci].component_id)!=cc ) continue;
      for( f_found=1,n=0; n<i; n++ ) if( cs_cmp[n]==ci ) f_found = 0;
      if( f_found ) break;
    }
    if( ci==uint(num_components) ) {
      pjpg_err( E_BADSOS, "scan references a component the frame does not define, or one twice" ); goto coro_done;
    }
    cur_comp_info[i] = &comp_info[ci]; cs_cmp[i] = ci;
state=&&m83;return; m83:     comp_info[ci].dc_tbl_no = (byte(coro2_hl=coro2_c)>>4);
    comp_info[ci].ac_tbl_no = (byte(coro2_hl&0xF));
    pf( "  Component %d: dc=%02X ac=%02X\n", cc, comp_info[ci].dc_tbl_no, comp_info[ci].ac_tbl_no );
  }
state=&&m84;return; m84:   Ss = coro2_c;
state=&&m85;return; m85:   Se = coro2_c;
state=&&m86;return; m86:   Ah = (byte(coro2_hl=coro2_c)>>4);
  Al = (byte(coro2_hl&0xF));
  if( sof_ls ) {
    pf( "  NEAR=%d, ILV=%d, point transform=%d\n", Ss, Se, Al );
    if( Se>2 ) pjpg_warn( "JPEG-LS interleave mode above 2" );
    if( Ah!=0 ) pjpg_warn( "JPEG-LS scan has a non-zero Ah" );
  } else if( sof_lossless ) {
    pf( "  predictor=%d, point transform=%d\n", Ss, Al );
    if( sof_diff ) {
      if( Ss!=0 ) pjpg_warn( "differential lossless predictor selector is not 0" );
    } else {
      if( (Ss<1) || (Ss>7) ) pjpg_warn( "lossless predictor selector outside 1..7" );
    }
    if( Se!=0 ) pjpg_warn( "lossless scan has a non-zero Se" );
    if( Ah!=0 ) pjpg_warn( "lossless scan has a non-zero Ah" );
  } else {
    pf( "  Ss=%d, Se=%d, Ah=%d, Al=%d\n", Ss, Se, Ah, Al );
  }
  if( progressive_mode ) {
    if( (Ss>Se) || (Se>63) ) pjpg_warn( "progressive scan spectral range outside 0..63" );
  } else if( !sof_lossless ) {
    if( (Ss!=0) || (Se!=63) ) pjpg_warn( "sequential scan is not a full 0..63 spectral selection" );
  }
  next_restart_num = 0;
  input_scan_number++;
  f_SOS=1;
  coro_done: state=0;
}
void pa_DRI( void ) { if_e1( state!=0 ) goto *state;

  if( l_tag<2 ) { pjpg_err( E_BADLEN, "DRI segment shorter than 2 bytes" ); goto coro_done; }
state=&&m87;return; m87: A=coro2_c;
state=&&m88;return; m88: B=coro2_c;
  restart_interval = ((A<<8)|B);
  pf( "Define Restart Interval %u\n", restart_interval );
  if( l_tag>0 ) pjpg_warn( "trailing bytes after the restart interval" );
  coro_done: state=0;
}
uint dnl_lines;
uint f_dnl;
uint exp_h, exp_v;
byte combuf[256];
uint comlen;
void pa_DNL( void ) { if_e1( state!=0 ) goto *state;

  if( l_tag<2 ) { pjpg_err( E_BADLEN, "DNL segment shorter than 2 bytes" ); goto coro_done; }
state=&&m89;return; m89: A=coro2_c;
state=&&m90;return; m90: B=coro2_c;
  dnl_lines = ((A<<8)|B);
  pf( "Define Number of Lines: %u\n", dnl_lines );
  if( dnl_lines==0 ) pjpg_warn( "DNL declares 0 lines" );
  if( image_height==0 ) { image_height = dnl_lines; f_dnl = 1; }
  coro_done: state=0;
}
void pa_EXP( void ) { if_e1( state!=0 ) goto *state;

  if( l_tag<1 ) { pjpg_err( E_BADLEN, "EXP segment shorter than 1 byte" ); goto coro_done; }
state=&&m91;return; m91:   exp_h = (byte(coro2_hl=coro2_c)>>4);
  exp_v = (byte(coro2_hl&0xF));
  pf( "Expand Reference Component: Eh=%u Ev=%u\n", exp_h, exp_v );
  if( (exp_h>1) || (exp_v>1) ) pjpg_warn( "EXP expansion flag is not 0 or 1" );
  coro_done: state=0;
}
void pa_COM( void ) { if_e1( state!=0 ) goto *state;

  comlen = 0;
  while( l_tag>0 ) {
    if( comlen+1 >= uint(DIM(combuf)) ) break;
state=&&m92;return; m92:     combuf[comlen] = coro2_c;
    comlen++;
  }
  combuf[comlen] = 0;
  for( i=0; i<comlen; i++ ) {
    if( (combuf[i]<0x20) || (combuf[i]>0x7E) ) combuf[i]='.';
  }
  pf( "Comment (%u bytes): %s%s\n", comlen + l_tag, combuf, l_tag ? " ..." : "" );
  state=0;
}
void pa_LSE( void ) { if_e1( state!=0 ) goto *state;

  if( l_tag<1 ) { pjpg_err( E_BADLEN, "LSE segment shorter than 1 byte" ); goto coro_done; }
state=&&m93;return; m93:   lse_id = coro2_c;
  if( lse_id==4 ) {
    if( l_tag<1 ) { pjpg_warn( "LSE segment shorter than its parameters" ); goto coro_done; }
state=&&m94;return; m94:     ls_wxy = coro2_c;
    if( (ls_wxy<2) || (ls_wxy>4) || (l_tag<2*ls_wxy) ) { pjpg_warn( "LSE of id 4: its sizes are not 2 to 4 bytes wide" ); goto coro_done; }
    ls_y = 0; ls_x = 0;
    for( i=0; i<2*ls_wxy; i++ ) {
state=&&m95;return; m95:       ls_v = coro2_c;
      if( i<ls_wxy ) ls_y = (ls_y<<8) | ls_v;
      else ls_x = (ls_x<<8) | ls_v;
    }
    pf( "JPEG-LS frame size: X=%u Y=%u\n", ls_x, ls_y );
    if( (ls_x>(1u<<18)) || (ls_y>(1u<<28)) ) { pjpg_warn( "LSE of id 4: the frame size is out of range" ); goto coro_done; }
    if( saw_SOF && sof_ls ) {
      if( (image_height==0) && ls_y ) image_height = ls_y;
      if( (image_width==0) && ls_x ) image_width = ls_x;
    }
    goto coro_done;
  }
  if( lse_id!=1 ) { pf( "JPEG-LS preset parameters, id %u: skipped\n", lse_id ); goto coro_done; }
  if( l_tag<10 ) { pjpg_warn( "LSE segment shorter than its parameters" ); goto coro_done; }
state=&&m96;return; m96: A=coro2_c;
state=&&m97;return; m97: B=coro2_c;
  ls_maxval = ((A<<8)|B);
state=&&m98;return; m98: A=coro2_c;
state=&&m99;return; m99: B=coro2_c;
  ls_t1 = ((A<<8)|B);
state=&&m100;return; m100: A=coro2_c;
state=&&m101;return; m101: B=coro2_c;
  ls_t2 = ((A<<8)|B);
state=&&m102;return; m102: A=coro2_c;
state=&&m103;return; m103: B=coro2_c;
  ls_t3 = ((A<<8)|B);
state=&&m104;return; m104: A=coro2_c;
state=&&m105;return; m105: B=coro2_c;
  ls_reset = ((A<<8)|B);
  pf( "JPEG-LS preset parameters: MAXVAL=%u T1=%u T2=%u T3=%u RESET=%u\n", ls_maxval, ls_t1, ls_t2, ls_t3, ls_reset );
  coro_done: state=0;
}
};
