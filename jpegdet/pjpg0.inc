
// The next nesting level is a full pjpg (declared in pjpg1.inc): a thumbnail is
// an ordinary JPEG, so it is parsed by an ordinary parser.  These members are
// declared here because the marker parsers below are pjpg0 members, but their
// bodies have to wait until pjpg is a complete type.
struct pjpg;

struct pjpg0 : cinfo {

  void* state;
  uint A,B,C,D;
  uint coro2_c;
  uint coro2_hl;

  uint tag_id;
  uint l_tag;
  uint f_SOS;  

  // Where the segment being parsed starts, and how big its payload is.  The
  // outer loop sets both once per segment, so a parser can say where in the
  // stream any byte it has read came from without anything being counted on
  // the byte-at-a-time path:  l_tag is what is left of the payload, so
  // seg_payload - l_tag is what has been eaten, and the payload itself begins
  // four bytes past the FF (marker, then the two-byte length).
  qword seg_pos;
  uint  seg_payload;
  qword tag_at( void ) { return seg_pos + 4 + qword(seg_payload - l_tag); }

  uint c_tag[256];

  // Recursion into an embedded JPEG thumbnail.  sub is the next level's parser,
  // or 0 at the deepest level, wired up by pjpg1 in pjpg.cpp.
  pjpg* sub;
  uint  sub_active;
  uint  n_thumb;

  // Every APPn and COM segment, for a caller that wants the images inside them.
  // Which segments can carry one is not a short list -- Exif and JFXX, but also
  // Photoshop's 8BIM resources, FlashPix streams, JUMBF boxes, XMP text and any
  // number of private MakerNotes -- so what is recorded is where the payloads
  // are, and looking inside them is the caller's.  Offsets are in this parser's
  // own input.  Only kept when f_segs is set; the list is malloc'd, survives the
  // parse, and is freed by the next one unless the caller has taken it.
  struct seg_rec {
    qword pos;       // the segment's FF
    qword th_pos;    // an Exif block's: where its thumbnail offset tag points
    qword th_fix;    //   and the value field of its thumbnail length tag; else 0
    uint  th_len;    //   and what that says
    uint  len;       // payload bytes, which start at pos+4
    uint  marker;
  };
  seg_rec* segs;     // must be 0 before the first parse
  uint  n_segs, segs_cap;
  uint  f_segs;
  uint  f_segs_lost;     // out of memory: the list is not complete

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

  // Thumbnail bytes arrive one at a time, because that is how a marker parser
  // is fed, but handing them over one at a time would cost a coroutine switch
  // -- two stack memcpys -- per byte.  They are batched through this buffer
  // instead, which keeps the handover streaming and bounded: a thumbnail is
  // never held whole.
  byte  sub_buf[4096];
  uint  sub_n;

  // Open a nested parse of nbytes of JPEG data; returns 0 if the depth limit
  // stops us, in which case the caller just discards the bytes as before.
  uint sub_begin( const char* what, uint nbytes );
  void sub_flush( void );
  void sub_end( void );

  void sub_feed( uint c ) {
    sub_buf[sub_n++] = byte(c);
    if( sub_n >= uint(DIM(sub_buf)) ) sub_flush();
  }

  // One thumbnail byte: to the nested parser if one is open, else discarded.
  void thumb_byte( uint c ) { if( sub_active ) sub_feed(c); }

  // Nesting depth: 0 for the file itself, 1 for a thumbnail inside it, and so
  // on.  Every line this parser prints is indented by it, so nested output is
  // visually contained in the segment that carried it.
  uint level;

  // Hooks for a caller that parses to locate rather than to report -- jpegdet
  // runs this parser speculatively at every candidate offset in a byte stream.
  // All of them default to 0, which is exactly pjpg's own behaviour, and none of
  // them is touched by pjpg0_init(): the frontend sets them once, before the
  // parse, the way it sets level and sub.
  uint f_quiet;        // swallow every pf() line
  uint f_stop_at_eoi;  // end the parse the moment EOI has been consumed, so the
                       // input pointer marks the exact end of one image
  uint f_bail_on_err;  // end the parse at the first fatal error, rather than
                       // carrying on to report every problem in the file
  uint f_check_scans;  // validate scan headers and their Huffman tables even
                       // when the entropy data is not being decoded.  Neither
                       // check needs the data, and skipping the data is no
                       // reason to accept a scan a decoder would reject.
  uint f_stop_at_soi2; // end the parse where a second image begins.  An image
                       // whose EOI is missing does not end anywhere a parser
                       // can see -- it just runs on into whatever follows --
                       // so the next SOI is the only honest boundary, and
                       // stopping there is what lets both images be recovered
                       // instead of one file holding the two of them
  uint f_stray_soi;    // an SOI that a damaged scan's data ran into, with no
                       // marker after it, is part of the damage

  // Error state.  A parser that detects a malformed field records it here and
  // exits via CORO_EXIT; the outer loop in pjpg1.inc then yields PJPG_ERR if
  // any of them stops a decoder (fatal_code).
  uint  err_code;
  uint  fatal_code;    // the first error that stops a decoder, else 0
  const char* err_msg;
  uint  n_err;
  uint  n_warn;

  // Things a conforming decoder refuses outright but that pjpg only notes and
  // walks past.  pjpg's job is to describe what is in a file; a detector's job
  // is to decide whether the file is one, and for that the difference between
  // "unusual" and "libjpeg stops here" is the whole question.
  uint  n_nonconf;

  // Frame flags derived from the SOF marker code, set by do_process() before
  // pa_SOF() runs.  They are members rather than parameters so that a resumed
  // parser never depends on its arguments being re-supplied.
  uint sof_prog, sof_arith, sof_lossless, sof_diff, sof_hier;
  // A JPEG-LS frame (SOF55, T.87).  sof_lossless is set with it, since what
  // that decides -- a data unit is a sample, there is no quantisation -- holds
  // for both; its scans are jls.inc's.
  uint sof_ls;
  // JPEG-LS: the last LSE's preset parameters (0 means the default, and SOI
  // clears them), and what pa_LSE needs across its reads.
  uint ls_maxval, ls_t1, ls_t2, ls_t3, ls_reset, lse_id;
  uint ls_wxy, ls_x, ls_y, ls_v;

  void pjpg0_init( void ) {
    bzero(c_tag);
    err_code = 0; fatal_code = 0; err_msg = 0; n_err = 0; n_warn = 0; n_nonconf = 0;
    sof_prog = sof_arith = sof_lossless = sof_diff = sof_hier = sof_ls = 0;
    // A parser object is reused across parses by jpegdet, so nothing may
    // survive into the next one.  sub_active in particular: a parse abandoned
    // inside a thumbnail would otherwise leave it set, and the next parse's
    // thumb_byte() would feed a sub-parser that was never sub_begin()'d.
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

  // A malformed field.  The segment's declared length still tells us where the
  // next marker starts, so parsing continues from there -- we abandon only this
  // segment, and report every problem in the file rather than the first.  The
  // run still ends with a PJPG_ERR yield and a non-zero exit status, unless
  // none of them stops a decoder (fatal_for_decoding()).
  void pjpg_err( uint code, const char* msg ) {
    n_err++;
    if( err_code==0 ) { err_code=code; err_msg=msg; }
    if( (fatal_code==0) && (code!=E_BADEXIF) ) fatal_code=code;
    pf( "ERROR [tag %02X]: %s\n", tag_id, msg );
  }

  // Is what went wrong something that stops a decoder?  A malformed Exif block
  // is not: it sits inside an APP1 payload that every decoder skips whole, so
  // the image decodes regardless of what the TIFF structure inside it says.
  // pjpg reports it because describing the file is its job; a detector deciding
  // whether these bytes are a usable image must not hold it against them, nor
  // let one hide a real error behind it, which asking about the first error
  // alone did.
  uint fatal_for_decoding( void ) { return fatal_code; }

  // Marker signatures are arbitrary file bytes; never send them to a terminal raw.
  byte pr( uint c ) { return ((c>=0x20) && (c<=0x7E)) ? byte(c) : byte('.'); }

  // Every parser writes through this rather than printf, so a nested level's
  // output is indented under the marker that contained it.
  #ifdef __GNUC__
  __attribute__((format(printf,2,3)))
  #endif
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

  #define coro2_get2E(f_LE,pos) ( (void)coro2_get2(), pos+=2, (f_LE?(B<<8)|A:(A<<8)|B) )
  #define coro2_get4E(f_LE,pos) ( (void)coro2_get4(), pos+=4, (f_LE?(D<<24)|(C<<16)|(B<<8)|A:(A<<24)|(B<<16)|(C<<8)|D) )

  #define coro2_getH() (byte(coro2_hl=coro2_get())>>4)
  #define coro2_getL() (byte(coro2_hl&0xF))

  // Leave a parser early.  A bare 'return' would skip CORO_END, leaving state
  // non-zero, so coro2_process() would report "wants more bytes" and the outer
  // loop would keep feeding the abandoned parser one byte at a time.
  #define CORO_EXIT goto coro_done

  // Bytes still unread in the current segment, as seen from inside a parser:
  // l_tag counts what is left AFTER the byte being processed right now.
  #define coro2_left() (l_tag)

  void do_process( void ) {

    switch( tag_id ) {
    case 0:      /*proc_MCU();*/ break;
    case M_DRI:  pa_DRI(); break;
    case M_DHT:  pa_DHT(); break;
    case M_DQT:  pa_DQT(); break;
    case M_DAC:  pa_DAC(); break;
    case M_DNL:  pa_DNL(); break;
    case M_EXP:  pa_EXP(); break;
    case M_COM:  pa_COM(); break;
    case M_SOS:  pa_SOS(); break;
    case M_APP0: pa_APP0(); break;
    case M_APP1: pa_APP1(); break;
    case M_APP2: case M_APP3: case M_APP4: case M_APP5:
    case M_APP6: case M_APP7: case M_APP8: case M_APP9:
    case M_APP10:case M_APP11:case M_APP12:case M_APP13:
    case M_APP14:case M_APP15: pa_APPn(); break;

    // Every frame header, plus DHP which shares the SOF syntax.  The process
    // flags follow directly from the marker code: bit 3 = arithmetic coding,
    // bit 2 = differential, low 2 bits = 0/1 sequential, 2 progressive,
    // 3 lossless.  DHT (C4), JPG (C8) and DAC (CC) are the holes in that range
    // and are dispatched above.
    case M_SOF0:  case M_SOF1:  case M_SOF2:  case M_SOF3:
    case M_SOF5:  case M_SOF6:  case M_SOF7:
    case M_SOF9:  case M_SOF10: case M_SOF11:
    case M_SOF13: case M_SOF14: case M_SOF15:
    case M_DHP:
      sof_hier     = (tag_id==M_DHP);
      sof_arith    = !sof_hier && ((tag_id&8)!=0);
      sof_diff     = !sof_hier && ((tag_id&4)!=0);
      sof_prog     = !sof_hier && ((tag_id&3)==2);
      sof_lossless = !sof_hier && ((tag_id&3)==3);
      sof_ls       = 0;
      pa_SOF();
      break;

    // JPEG-LS: its frame header, which has SOF's syntax, and its parameters.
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
    if( sof_ls )       return "JPEG-LS frame";
    if( sof_lossless ) return sof_diff ? "Differential lossless frame" : "Lossless frame";
    if( sof_prog )     return sof_diff ? "Differential progressive frame" : "Progressive frame";
    return sof_diff ? "Differential sequential frame" : "Sequential frame";
  }

  #include "tag_APP0.inc"
  #include "tag_APP1.inc"
  #include "tag_APPn.inc"
  #include "tag_DHT.inc"
  #include "tag_SOF.inc"
  #include "tag_DQT.inc"
  #include "tag_DAC.inc"
  #include "tag_SOS.inc"
  #include "tag_DRI.inc"
  #include "tag_misc.inc"
  #include "tag_LSE.inc"

};
