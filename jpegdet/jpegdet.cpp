
// jpegdet -- find the JPEG images in an arbitrary byte stream, extract each one
// as a file a decoder will accept, and keep enough beside them to put the
// original stream back together byte for byte.
//
//   jpegdet c <input> <prefix>     ->  <prefix>00000000.jpg, ... and <prefix>.jdm
//   jpegdet d <prefix> <output>    ->  the original <input>, exactly
//
// The detector is pjpg: every candidate offset is handed to the same parser
// that pjpg.cpp drives over a whole file, and a candidate is a JPEG only if
// that parser walks it from SOI to EOI without a fatal error.  That is a much
// stronger test than a signature scan -- it validates every segment length,
// every table definition and (unless -s is given) every entropy-coded scan --
// and it is also what tells us where the image *ends*, which a signature scan
// cannot: the end of the last scan's entropy data is only knowable by decoding
// it, and EOI is a two-byte pattern that occurs inside entropy data all the
// time.
//
// The structure follows rawdet.cpp: scan for a candidate, run the decoder on
// it, and on a match write the matched bytes to their own file while the bytes
// in between accumulate as literal data.  Where rawdet writes its literals to
// one container file and its gap lengths to another, jpegdet keeps both in a
// single metainfo file, so restoration needs only the prefix.

// Streams big enough to be worth carving are routinely bigger than 2 GB, and
// this has to be set before the first system header, not after it.
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif

#include <stdarg.h>   // for pjpg0::pf(), the indenting printf

#include "common.inc"

// fseek/ftell take and return long, which is 32 bits on Windows and on 32-bit
// Linux.  Everything here addresses the input by absolute offset, so a 2 GB
// wrap would not fail loudly -- it would carve the wrong bytes.
#if defined(_MSC_VER)
  #define jd_seek(f,o)  _fseeki64( (f), (__int64)(o), SEEK_SET )
  #define jd_seekend(f) _fseeki64( (f), 0, SEEK_END )
  #define jd_tell(f)    _ftelli64( (f) )
  typedef __int64 jd_off;
#else
  #define jd_seek(f,o)  fseeko( (f), (off_t)(o), SEEK_SET )
  #define jd_seekend(f) fseeko( (f), 0, SEEK_END )
  #define jd_tell(f)    ftello( (f) )
  typedef off_t jd_off;
#endif

#include "coro3b.inc"

#include "cinfo.inc"
#include "jstd.inc"

#include "pjpg0j.inc"
#include "pjpg1.inc"

//=============================================================================
// Little-endian scalar I/O.
//
// Written a byte at a time on purpose: the metainfo file is read back by a
// build that may not share this one's word size, alignment rules or byte
// order, and a struct written with fwrite would agree with none of them.
//=============================================================================

static void put_u32( FILE* g, uint v ) {
  uint i; for( i=0; i<4; i++ ) putc( (v>>(8*i)) & 0xFF, g );
}

static void put_u64( FILE* g, qword v ) {
  uint i; for( i=0; i<8; i++ ) putc( uint(v>>(8*i)) & 0xFF, g );
}

// Every getter reports failure through f_bad rather than a return value, so a
// truncated metainfo file is caught once at the end of a record instead of at
// every field.
static uint f_bad;

static uint get_u32( FILE* f ) {
  uint i,v,c; v=0;
  for( i=0; i<4; i++ ) { c=uint(getc(f)); if( c==uint(EOF) ) { f_bad=1; return 0; } v |= (c&0xFF)<<(8*i); }
  return v;
}

static qword get_u64( FILE* f ) {
  uint i,c; qword v; v=0;
  for( i=0; i<8; i++ ) { c=uint(getc(f)); if( c==uint(EOF) ) { f_bad=1; return 0; } v |= qword(c&0xFF)<<(8*i); }
  return v;
}

//=============================================================================
// FNV-1a, 64-bit.
//
// Not a cryptographic hash and not meant to be one: it exists so that "d" can
// prove it rebuilt the stream it was given rather than a plausible-looking one,
// and so that an edited .jpg between "c" and "d" is reported instead of
// silently baked into the output.
//=============================================================================

struct Fnv {
  qword h;
  void init( void ) { h = 14695981039346656037ULL; }
  void add( const byte* p, uint n ) {
    uint i;
    for( i=0; i<n; i++ ) { h ^= p[i]; h *= 1099511628211ULL; }
  }
};

//=============================================================================
// The metainfo file.
//
//   "JPEGDET2"  u32 version
//   then a sequence of records, each introduced by one tag byte:
//     'I'  u64 gap_len, gap_len bytes           the stream before a top-level image
//     'D'  an image definition                  that image, straight after its gap
//     'C'  an image definition                  an image lifted out of another
//     'P'  a kind 1 or 2 replacement, as below  a piece of one of those, that was
//                                               lifted out of no image: the one it
//                                               was in is damaged, and still there
//     'E'  u64 tail_len, tail_len bytes, u64 orig_size, u64 orig_hash, "JDMEND"
//
//   an image definition:
//     u32 index      which <prefix>NNNNNNNN.jpg holds it
//     u64 file_len   bytes of that file that are image data
//     u32 add_len    bytes of it that are not (a synthesised EOI)
//     u32 flags
//     u64 orig_len   what undoing the edits has to produce
//     u32 n_edits, then for each, in increasing order of at:
//       u64 at       offset in the reassembled image where it applies
//       u32 drop     bytes of the file to skip there: what "c" put in their place
//       u8  kind, and what goes back instead:
//         0   u32 len, len bytes
//         1   u32 child, u64 off, u64 len      that much of the child's own bytes
//         2   u32 child, u64 off, u64 len,     that much of the child's bytes as
//             u32 line, u8 eol, u8 pad         base64 text, laid out like this
//
// Record-tagged rather than counted so that "c" can write it in one forward
// pass: the number of images is not known until the input is exhausted, and a
// header field patched by seeking back is a field that is wrong whenever the
// program is killed.  The size and hash live in the terminator for the same
// reason.  A nested image's definition is written before the definition of the
// image that carried it, so a single forward pass through the file is also all
// "d" needs -- everything a definition refers to has already been read.
//
// The image bytes themselves are not here -- they are the .jpg files, which is
// the whole point.  What is here is everything needed to undo the two things
// "c" does to an image: the gap of stream data before it, and the images lifted
// out of it.  index names the file rather than leaving it implicit in record
// order, so a deleted or renamed .jpg is an error message instead of a silently
// misassembled output.
//
// Version 2 said where a thumbnail went and what the patch around it overwrote,
// which is less than this says; "d" still reads it, as the edits it amounts to.
//=============================================================================

#define JDM_MAGIC   "JPEGDET2"
#define JDM_END     "JDMEND"
#define JDM_VERSION 3

enum {
  JDR_IMAGE = 'I',      // the gap before a top-level image
  JDR_IMAGE_DEF = 'D',  // that image's own definition, straight after the gap
  JDR_CHILD = 'C',      // an image lifted out of another image
  JDR_PIECE = 'P',      // where a piece of one goes that no other image holds
  JDR_END   = 'E',
};

enum {
  JDF_ADDED_EOI = 1,   // the .jpg carries an EOI that the stream did not
  JDF_BAD_SCAN  = 2,   // accepted with entropy data that did not decode
  JDF_MULTI_SOI = 4,   // cut short by the next image's SOI, not by an EOI
  JDF_THUMB     = 8,   // this image was lifted out of another
  JDF_NONCONF   = 16,  // a lifted one that decodes, but breaks a rule that makes
                       // some decoders refuse it (no DQT, a reserved marker)
};

enum { JDE_LIT = 0, JDE_RAW = 1, JDE_B64 = 2 };   // edit kinds

enum { JD_MAX_TDEPTH = 32 };   // how deep the extraction will follow nested images

//=============================================================================
// Where an image's bytes are: the input file, or a block of memory for one that
// had to be put together first -- from pieces in several segments, or out of
// base64 text.
//=============================================================================

struct Src {
  FILE*       f;
  const byte* m;
  qword       size;

  void init( FILE* _f, qword _size )       { f=_f; m=0; size=_size; }
  void init( const byte* _m, qword _size ) { f=0; m=_m; size=_size; }

  // Returns how many of the len bytes at `at` there are.
  uint read( qword at, void* p, uint len ) {
    if( at>=size ) return 0;
    if( qword(len)>size-at ) len = uint(size-at);
    if( m ) { memcpy( p, m+at, len ); return len; }
    if( jd_seek( f, at )!=0 ) return 0;
    return uint( fread( p, 1, len, f ) );
  }
  uint get( qword at, void* p, uint len ) { return read( at, p, len )==len; }
};

// A malloc'd array that grows.  Plain data on purpose: it is copied by value,
// and whoever holds the last copy calls done().
template <typename T> struct Vec {
  T*     p;
  size_t n, cap;
  void init( void ) { p=0; n=0; cap=0; }
  void done( void ) { free(p); init(); }
  uint room( size_t k ) {               // k more
    size_t c; T* q;
    if( k<=cap-n ) return 1;
    c = (n+k)*2;
    if( c<16 ) c = 16;
    q = (T*)realloc( p, c*sizeof(T) );
    if( q==0 ) return 0;
    p = q; cap = c;
    return 1;
  }
  uint add( const T& x ) { if( !room(1) ) return 0; p[n++] = x; return 1; }
};

//=============================================================================
// One speculative parse.
//
// pjpg is a coroutine: it asks for input by yielding 1 and is otherwise driven
// exactly the way CoroFileProc drives it over a whole file.  The one thing
// added here is the absolute position, which the frontend can compute at any
// yield because feed() keeps stream_base at the first byte of the block the
// parser was last given.
//=============================================================================

// The first block is small because most candidates are not images and say so at
// once.
enum { JD_INPBUF = 1<<16, JD_INPFIRST = 1<<12 };

struct JpegProbe {

  pjpg P;

  ALIGN(4096) byte inpbuf[JD_INPBUF];
  byte outbuf[16];              // pjpg never writes, but the pin must be valid

  uint  f_entropy;              // decode the scans (slow, certain) or skip them
  uint  f_relaxed;              // accept an image whose entropy data is damaged
  uint  f_tail;                 // accept a final image the stream cut short
  uint  f_segs;                 // record where the APPn and COM segments are
  qword sof_limit;              // give up on a candidate that has read this far
                                // without producing a frame header

  // Filled in by probe():
  qword end_pos;                // absolute offset one past the last byte used
  qword rd;                     // and of the last one read
  uint  f_eoi;                  // the parse ended on a real EOI
  uint  f_scan_bad;             // some scan did not decode cleanly
  uint  f_multi_soi;            // two images ran together inside this one
  uint  f_nonconf;              // a nested one accepted although a decoder may not
  const char* why;              // why the candidate was turned down, for -v

  void init( void ) {
    f_entropy = 1; f_relaxed = 0; f_tail = 0; f_segs = 0;
    sof_limit = 16u<<20;
    why = "";
    P.segs = 0; P.segs_cap = 0;
  }

  uint no( const char* reason ) { why = reason; return 0; }

  // The segment list of the last parse, handed over: the next parse starts a
  // new one, and the caller frees this one.
  uint take_segs( pjpg0::seg_rec*& p ) {
    uint n = P.n_segs;
    p = P.segs;
    P.segs = 0; P.segs_cap = 0; P.n_segs = 0;
    return n;
  }

  // Every component of a DCT frame has to name a quantisation table that some
  // DQT actually defined.  pjpg does not need the values -- it never
  // dequantises -- so nothing in the parse trips over a missing one, but
  // libjpeg stops dead ("Quantization table 0x00 was not defined"), which makes
  // this the difference between carving a file that opens and one that does
  // not.  Lossless and hierarchical frames carry no quantisation at all.
  uint quant_tables_present( void ) {
    uint i,q;
    if( P.sof_lossless || P.sof_hier ) return 1;
    if( P.num_components<1 ) return 0;
    for( i=0; i<uint(P.num_components); i++ ) {
      q = uint(P.comp_info[i].quant_tbl_no);
      if( q>=uint(DIM(P.quant_tbl)) ) return 0;   // pa_SOF rejects this already
      if( P.quant_tbl[q].f_undef ) return 0;
    }
    return 1;
  }

  // Parse from absolute offset start, seeing nothing at or past limit.
  // Returns 1 if what is there is a JPEG.
  //
  // f_nested asks the question for an image inside another one's segment, whose
  // end is then the limit.  Two things are different there.  An image the
  // segment cuts short ends exactly at the limit, which is as real a boundary
  // as another image's SOI.  And since the segment's length bounds what a wrong
  // guess can swallow, one whose scans all decode is taken even where a decoder
  // might refuse it over a formality.
  uint probe( Src& S, qword start, qword limit, uint f_nested=0 ) {
    uint r;
    P.dnl_hint = 0; P.jl_cs = 0;
    r = probe1( S, start, limit, f_nested );

    // The frame declared 0 lines and a DNL after the scan supplied the number.
    // The scan was over by then, so it was skipped rather than decoded; now
    // that the height is known, look again.
    if( P.f_dnl && P.dnl_lines && f_entropy && (P.n_frame==1) ) {
      P.dnl_hint = P.dnl_lines;
      r = probe1( S, start, limit, f_nested );
    }
    // A JPEG-LS scan that can be read two ways, and was not readable the first.
    if( !r && P.jl_low && P.n_scan_bad ) {
      P.jl_cs = 1;
      r = probe1( S, start, limit, f_nested );
    }
    P.dnl_hint = 0; P.jl_cs = 0;
    return r;
  }

  uint probe1( Src& S, qword start, qword limit, uint f_nested ) {
    uint r,l;

    P.coro_init();
    P.level         = 0;
    // No recursion is needed to find the images inside this one, and none is
    // wanted: the parser says where the segments are, and each image found in
    // them is probed on its own, which both vouches for it and finds what it
    // carries in turn.
    P.sub            = 0;
    P.f_segs         = f_segs;
    P.f_entropy      = f_entropy;
    P.f_quiet        = 1;        // a detector is not a reporter
    P.f_stop_at_eoi  = 1;        // stop with the pointer exactly past the D9
    P.f_bail_on_err  = 1;        // a wrong guess must be cheap
    P.f_stop_at_soi2 = 1;        // cut an EOI-less image where the next begins
    P.f_stray_soi    = f_relaxed;
    P.f_check_scans  = !f_entropy;  // -s still checks what costs nothing
    P.addout( outbuf, uint(sizeof(outbuf)) );

    end_pos = start; f_eoi = 0; f_scan_bad = 0; f_multi_soi = 0; f_nonconf = 0; why = "";

    P.stream_base = start;
    P.addinp( inpbuf, 0 );
    rd = start;

    while(1) {
      r = P.coro_call( &P );
      if( r!=1 ) break;

      // A candidate that is not a JPEG can still parse for a very long way
      // without a fatal error: any byte in C0..FE is a marker with a length,
      // so random data reads a random length and skips it, over and over.  The
      // one thing it will not do is produce a frame header, and a real image
      // has one within its first few segments -- APPn payloads are capped at
      // 64 KB each, so even a file carrying a chunked ICC profile and an MPF
      // index gets there in well under this.  Without the cap, a stream with
      // many false signatures costs a full read of the tail for each one.
      if( (P.saw_SOF==0) && (rd-start > sof_limit) ) return no( "no frame header within the probe limit" );

      l = (rd==start) ? uint(JD_INPFIRST) : uint(JD_INPBUF);
      if( qword(l)>limit-rd ) l = uint(limit-rd);
      if( l ) l = S.read( rd, inpbuf, l );
      if( l==0 ) P.f_quit = 1;   // get() and friends do not survive a second
      P.feed( inpbuf, l );       // failed read, so tell them once
      rd += l;
    }

    end_pos     = P.at();
    f_eoi       = P.eoi_reached;
    f_scan_bad  = (P.n_scan_bad!=0);
    f_multi_soi = (P.n_soi>1) && (P.eoi_reached==0);

    // The parse stopped on the SOI of the next image, having consumed its two
    // bytes.  This one ends just before them.
    if( f_multi_soi ) {
      if( end_pos < start+2 ) return no( "second SOI overlaps the first" );
      end_pos -= 2;
    }

    // --- the acceptance predicate ------------------------------------------
    // A real image starts with SOI, declares a frame, has at least one scan,
    // ends on EOI, and holds nothing a decoder would refuse.
    //
    // The error comes first because it explains the rest: when a parser gave up
    // on a malformed field, "bad Huffman table" is why the candidate is not a
    // JPEG, and "no frame header" is only what that error prevented.
    why = "";
    if( P.fatal_for_decoding() ) return no( jpeg_err_name(P.fatal_code) );
    if( !P.saw_SOI )     return no( "no SOI" );
    if( !P.saw_SOF )     return no( "no frame header" );
    if( P.n_scan<1 )     return no( "no scan" );
    if( end_pos<=start ) return no( "empty" );

    // Y==0 in a frame header means the height arrives later, in a DNL segment
    // (T.81 B.2.2), and pa_DNL writes it into image_height when it does.  Still
    // zero at the end of the image means no DNL ever came, so the frame never
    // had a height at all -- libjpeg calls that "Empty JPEG image".
    if( P.image_height==0 ) return no( "frame height is 0 and no DNL supplied one" );
    if( P.image_width==0 )  return no( "frame width is 0 and no LSE supplied one" );

    // Anything a conforming decoder refuses outright.  pjpg walks past a
    // reserved marker or a sub-minimal segment length and says so; a file
    // carved with one in it would not open, so it is not carved.
    if( P.n_nonconf || !quant_tables_present() ) {
      if( f_nested && P.n_scan_dec && (P.n_scan_dec==P.n_scan) && (P.n_frame==1) )
        f_nonconf = 1;
      else if( P.n_nonconf ) return no( "a segment a conforming decoder refuses" );
      else return no( "a component's quantisation table was never defined" );
    }

    // Then the entropy data, when we decoded it.  n_scan_bad counts scans that
    // were decodable in principle and did not decode; scans pjpg cannot decode
    // at all -- hierarchical, lossless arithmetic -- are never counted, so a
    // valid SOF11 image is still accepted here.
    //
    // Nor does it count against a nested image.  Out in a stream the data is what
    // tells an image from something that starts like one; a segment that holds
    // all of an image from SOI to EOI has already answered that, and a thumbnail
    // with a bad byte in it is still the thumbnail.
    if( P.eoi_reached ) {
      if( f_scan_bad && !f_relaxed && !f_nested ) return no( "entropy data did not decode" );
      return 1;
    }

    // No EOI.  The image ends somewhere the parser cannot see by itself, so it
    // is only carved where the end is knowable some other way:
    //
    //  * the next image's SOI, which stopped the parse above.  A real boundary,
    //    so this is done by default.
    //  * the end of the segment that holds it, for a nested image.
    //  * the end of the stream, under -t.  "The parser ran out of input" and
    //    "the image ends here" are the same statement only for the last thing
    //    in the file; anywhere else it would swallow everything that follows.
    //
    // Either way the last scan was cut off mid-data, so its failure to decode
    // is the truncation itself rather than evidence of a bad guess, but the ones
    // before it were whole.  At least one scan must still have been decoded, so
    // that something was verified rather than merely parsed.
    if( !f_multi_soi ) {
      if( !f_nested && !f_tail ) return no( "no EOI (use -t to carve a truncated last image)" );
      if( end_pos!=limit )       return no( "no EOI, and not the last thing in the stream" );
    }
    if( f_entropy ) {
      if( P.n_scan_dec<1 ) return no( "no EOI and no scan decoded" );
      if( !f_relaxed && !f_nested && (P.n_scan_bad - (P.e_scan_ok==0) > 0) ) return no( "entropy data did not decode" );
    }

    return 1;
  }
};

// probe() for what is inside a segment, [start,limit) being what there is of it.
//
// A damaged image is accepted there, and one that has lost its EOI, or got a
// marker in its data that skips past it, runs on into whatever comes next.  If
// that is an image with nothing wrong with it, it is not this one's: this one
// ends where that one starts.
static uint probe_nested( JpegProbe& PR, Src& S, qword start, qword limit ) {
  enum { TRIES=64 };
  pjpg0::seg_rec* q;
  uint  i,l,m,n,ok,inside;
  qword at,end,c;
  byte  b[4096];

  ok = PR.probe( S, start, limit, 1 );
  if( !ok || !PR.f_scan_bad ) return ok;

  end = PR.end_pos; c = 0; n = 0;
  m = PR.take_segs( q );
  for( at=start+2; (c==0) && (n<TRIES) && (at+3<=end); at+=l-2 ) {
    l = S.read( at, b, uint(sizeof(b)) );
    if( l<3 ) break;
    for( i=0; (i+3<=l) && (at+i+3<=end) && (c==0) && (n<TRIES); i++ ) {
      if( (b[i]!=0xFF) || (b[i+1]!=0xD8) || (b[i+2]!=0xFF) ) continue;
      n++;
      if( !PR.probe( S, at+i, limit, 1 ) || !PR.f_eoi || PR.f_scan_bad || PR.f_nonconf ) continue;
      // Its own thumbnail is another matter.
      uint k;
      for( k=0,inside=0; (k<m) && !inside; k++ )
        inside = (q[k].pos+4<=at+i) && (PR.end_pos<=q[k].pos+4+q[k].len);
      if( !inside ) c = at+i;
    }
  }
  free( q );
  return PR.probe( S, start, c ? c : limit, 1 );    // its segments again, too
}

//=============================================================================
// The candidate scanner.
//
// SOI is FF D8, and a conforming stream cannot put anything but another FF after
// it (T.81 B.1.1.3).  Decoders are not that strict -- they skip to the next
// marker -- so by default neither is this, and -A asks for the third byte.  It
// is what keeps the number of speculative parses down: FF D8 alone turns up
// about 256 times as often in high-entropy data, and each one costs a parse.
//=============================================================================

enum { JD_SCANBUF = 1<<16, JD_SIGLEN = 3 };

struct SigScan {
  uint  siglen;    // 3 = FF D8 FF, 2 = FF D8
  FILE* f;
  byte  buf[JD_SCANBUF];
  qword base;      // absolute offset of buf[0]
  uint  fill;      // valid bytes in buf

  void init( FILE* _f, uint _siglen ) { f=_f; siglen=_siglen; base=0; fill=0; }

  // First offset >= from that starts FF D8 FF, or all-ones if there is none.
  //
  // The window is kept across calls, because the caller comes back here after
  // every rejected candidate -- at from = s+2, two bytes into the buffer it
  // just searched.  Re-reading from disk each time would make a stream full of
  // false signatures cost O(n) reads per candidate instead of O(n) in total.
  qword find( qword from, qword file_size ) {
    uint i,l,off;

    while(1) {

      if( from+siglen>file_size ) return ~qword(0);

      // Already covered by what is in hand?
      if( (fill>=siglen) && (from>=base) && (from+siglen<=base+fill) ) {
        off = uint(from-base);
        for( i=off; i+siglen<=fill; i++ ) {
          if( buf[i]!=0xFF ) continue;
          if( buf[i+1]!=0xD8 ) continue;
          if( (siglen>2) && (buf[i+2]!=0xFF) ) continue;
          return base+i;
        }
        // Not in this window.  A signature may still straddle its end, so the
        // next one can only start in the last siglen-1 bytes.
        from = base+fill-(siglen-1);
        if( from+siglen>file_size ) return ~qword(0);
      }

      // Refill from `from`.  Every refill advances base by at least
      // JD_SCANBUF-(JD_SIGLEN-1), so the whole scan reads the input once.
      if( jd_seek( f, from )!=0 ) { fill=0; return ~qword(0); }
      base = from;
      l = uint( fread( buf, 1, JD_SCANBUF, f ) );
      fill = l;
      if( l<siglen ) return ~qword(0);
    }
  }
};

//=============================================================================

static uint f_verbose = 0;

// fclose is the last chance a buffered write has to fail, and on a full disk it
// is usually the only one that does.  Everything written here is either a file
// the caller will rely on being complete or a metainfo file that claims the
// rest are -- so no output file is closed anywhere except through this.
static uint close_ok( FILE* f ) {
  uint bad;
  bad = (fflush(f)!=0) || ferror(f);
  if( fclose(f)!=0 ) bad = 1;
  return !bad;
}

// All-ones if the length cannot be learned.  Distinguishing that from a length
// of zero matters: an empty file is a perfectly good input that carves to an
// empty metainfo, while a pipe or a character device is one this cannot carve
// at all -- every candidate is revisited by seeking -- and reporting success
// after writing nothing would be a silent loss.
static qword file_size_of( FILE* f ) {
  jd_off n;
  if( jd_seekend(f)!=0 ) return ~qword(0);
  n = jd_tell( f );
  if( n<0 ) return ~qword(0);
  return qword(n);
}

// Everything that is read goes through here.  f_wrerr says, when something did
// not finish, that it was the writing: a short read is an input that changed
// under us, a short write is an output that will be wrong.
static byte copybuf[1<<16];
static uint f_wrerr;

//=============================================================================
// c: detect and extract
//=============================================================================

static SigScan SC;

//=============================================================================
// base64, as XMP carries a thumbnail in it.
//
// Text has to come back exactly, so what is remembered of it is how it was laid
// out: the line length, what ends a line, and whether it was padded.  Anything
// those three do not reproduce is left where it is.
//=============================================================================

struct B64Form { uint line; byte eol, pad; };    // line 0: all of it on one

static const char* const b64_eol[] = { "\n", "\r\n", "\r", "&#xA;", "&#10;", "\\n", "\\r\\n" };

static int b64_val( uint c ) {
  if( (c>='A') && (c<='Z') ) return int(c-'A');
  if( (c>='a') && (c<='z') ) return int(c-'a')+26;
  if( (c>='0') && (c<='9') ) return int(c-'0')+52;
  return c=='+' ? 62 : c=='/' ? 63 : -1;
}

static uint b64_putc( Vec<byte>& t, const B64Form& F, uint& col, uint c ) {
  const char* e;
  if( F.line && (col==F.line) ) {
    for( e=b64_eol[F.eol]; *e; e++ ) if( !t.add( byte(*e) ) ) return 0;
    col = 0;
  }
  col++;
  return t.add( byte(c) );
}

static uint b64_encode( const byte* p, size_t n, const B64Form& F, Vec<byte>& t ) {
  static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t i;
  uint v,k,j,col;
  col = 0; t.n = 0;
  for( i=0; i<n; i+=3 ) {
    k = uint( (n-i<3) ? n-i : 3 );
    v = uint(p[i])<<16;
    if( k>1 ) v |= uint(p[i+1])<<8;
    if( k>2 ) v |= uint(p[i+2]);
    for( j=0; j<4; j++ ) {
      if( j<=k ) { if( !b64_putc( t, F, col, uint(abc[(v>>(18-6*j))&63]) ) ) return 0; }
      else if( F.pad ) { if( !b64_putc( t, F, col, '=' ) ) return 0; }
    }
  }
  return 1;
}

// Read base64 text from the start of t: the bytes go to out, the layout to F.
// Returns the length of the text, or 0 if it is not base64 that b64_encode()
// would write the same way.
static size_t b64_decode( const byte* t, size_t n, Vec<byte>& out, B64Form& F ) {
  size_t i,last,nd,np,l,best;
  uint acc,k,kind,q;
  int  v;
  Vec<byte> again;

  out.n = 0; F.line = 0; F.eol = 0; F.pad = 0;
  i = last = nd = np = 0; acc = 0; k = 0;
  while( i<n ) {
    v = np ? -1 : b64_val( t[i] );
    if( v>=0 ) {
      acc = (acc<<6) | uint(v); nd++; last = ++i;
      if( ++k==4 ) {
        if( !out.room(3) ) return 0;
        out.p[out.n++] = byte(acc>>16); out.p[out.n++] = byte(acc>>8); out.p[out.n++] = byte(acc);
        acc = 0; k = 0;
      }
      continue;
    }
    if( (t[i]=='=') && (np<2) ) { np++; last = ++i; continue; }
    best = 0; kind = 0;
    for( q=0; q<uint(DIM(b64_eol)); q++ ) {
      l = strlen( b64_eol[q] );
      if( (l>best) && (l<=n-i) && (memcmp( t+i, b64_eol[q], l )==0) ) { best = l; kind = q; }
    }
    if( (best==0) || (F.line && (kind!=F.eol)) ) break;
    if( F.line==0 ) {
      if( (nd+np==0) || (nd+np>0xFFFFFF) ) return 0;
      F.line = uint(nd+np); F.eol = byte(kind);
    }
    i += best;
  }
  if( k==1 ) return 0;
  if( !out.room(2) ) return 0;
  if( k==2 ) out.p[out.n++] = byte(acc>>4);
  if( k==3 ) { out.p[out.n++] = byte(acc>>10); out.p[out.n++] = byte(acc>>2); }
  F.pad = byte(np>0);

  again.init();
  if( !b64_encode( out.p, out.n, F, again ) || (again.n!=last) || memcmp( again.p, t, last ) ) last = 0;
  again.done();
  return last;
}

//=============================================================================
// Finding the images inside an image.
//
// An Exif thumbnail is the common case and there the format says where to look,
// but it is far from the only one: Photoshop keeps its preview in an 8BIM
// resource, cameras put a second, larger one in the MakerNote, FlashPix wraps
// one in an OLE stream, JUMBF puts them in boxes, XMP in base64 text.  What they
// have in common is that they are whole JPEGs in the payload of an APPn or COM
// segment, so that is what is looked for: every FF D8 FF in such a payload is
// tried, and the probe decides.  Where the format does say where an image
// starts, FF D8 alone is enough.
//
// Most fit their segment.  One that does not goes on in the segments after it,
// behind a header of its own each time; those are put together first, and if the
// result is not an image, what the first segment has is still taken when it is
// one that was cut off exactly there.
//=============================================================================

struct Piece { qword at; uint len; };     // some bytes in one segment

struct Nest {                  // one image found in another
  Src   S;                     // where it can be read from
  qword beg, end;              // and its extent there
  uint  flags;                 // JDF_*
  uint  add_len;
  uint  seg;                   // the segment it starts in (its index in the list)
  uint  n_segs;                // its own segments
  pjpg0::seg_rec* segs;
  byte* mem;                   // S's memory, if it is this one's
  uint  b64; B64Form form;     // it is base64 text there
  uint  form_ext;              //   in Extended XMP
  Vec<Piece> pc;               // where it lies in the image that carries it
};

enum { JD_NEST_TRIES = 256 };  // candidates tried per image before giving up on more

static JpegProbe PR;

static uint be32( const byte* p ) { return (uint(p[0])<<24)|(uint(p[1])<<16)|(uint(p[2])<<8)|p[3]; }

// The header a segment puts before its part of something that spans several, or
// 0 if this is not such a segment.
enum { XMPEXT_SIG = 35, XMPEXT_HDR = 75, FPXR_HDR = 13, PS3_HDR = 14 };

static uint gather_header( uint marker, const byte* p, uint len ) {
  uint h;
  if( (len>=16) && (p[0]=='J') && (p[1]=='P') ) {            // a JUMBF box, ISO 19566-5
    h = (be32(p+8)==1) ? 24 : 16;
    return len>h ? h : 0;
  }
  if( (marker==M_APP2) && (len>FPXR_HDR) && (memcmp( p, "FPXR", 5 )==0) && (p[6]==2) ) return FPXR_HDR;
  if( (marker==M_APP1) && (len>XMPEXT_HDR) && (memcmp( p, "http://ns.adobe.com/xmp/extension/", XMPEXT_SIG )==0) ) return XMPEXT_HDR;
  if( (marker==M_APP13) && (len>PS3_HDR) && (memcmp( p, "Photoshop 3.0", PS3_HDR )==0) ) return PS3_HDR;
  return 0;
}

// Whether the segment with payload q goes on from the one with payload p, which
// had h bytes of header and len bytes in all.
static uint gather_next( uint h, const byte* p, uint len, const byte* q, uint qlen ) {
  if( qlen<=h ) return 0;
  switch( h ) {
  case XMPEXT_HDR: return (memcmp( p, q, 71 )==0) && (be32(q+71)==be32(p+71)+(len-h));
  case FPXR_HDR:   return (memcmp( p, q, 9 )==0) && (be32(q+9)==be32(p+9)+(len-h));
  case PS3_HDR:    return memcmp( p, q, h )==0;
  default:         return (memcmp( p, q, 4 )==0) && (be32(q+4)==be32(p+4)+1) && (memcmp( p+8, q+8, h-8 )==0);
  }
}

static void nest_free( Nest& N ) { free( N.segs ); free( N.mem ); N.pc.done(); }

struct Finder {
  Src   S;                                  // the image being searched
  const pjpg0::seg_rec* segs;
  uint  n_segs;
  Vec<Nest> found;
  byte  pay[1<<16];                         // the payload being searched
  byte  hdr[2][XMPEXT_HDR+1];
  uint  tries;
  uint  f_err;

  // What the probe just accepted, as a Nest.
  void take( Nest& N, Src& T, qword beg ) {
    N.S = T; N.beg = beg; N.end = PR.end_pos;
    N.flags = JDF_THUMB; N.add_len = 0;
    if( !PR.f_eoi )      { N.flags |= JDF_ADDED_EOI; N.add_len = 2; }
    if( PR.f_scan_bad )  N.flags |= JDF_BAD_SCAN;
    if( PR.f_multi_soi ) N.flags |= JDF_MULTI_SOI;
    if( PR.f_nonconf )   N.flags |= JDF_NONCONF;
    N.n_segs = PR.take_segs( N.segs );
  }

  uint add( Nest& N ) {
    if( found.add( N ) ) return 1;
    nest_free( N );
    f_err = 1;
    return 0;
  }

  // Everything from byte o of segment k's payload on, through the segments that
  // continue it, into out; where each part came from into pc.  Returns how many
  // segments that is.
  uint gather( uint k, uint h, uint o, Vec<byte>& out, Vec<Piece>& pc ) {
    uint i,cur;
    Piece q;
    out.n = 0; pc.n = 0;
    q.at = segs[k].pos+4+o; q.len = segs[k].len-o;
    if( !out.room( q.len ) || !pc.add( q ) ) { f_err=1; return 0; }
    memcpy( out.p, pay+o, q.len ); out.n = q.len;
    memcpy( hdr[0], pay, h );
    cur = 0;
    for( i=k+1; i<n_segs; i++ ) {
      const pjpg0::seg_rec& a = segs[i-1];
      const pjpg0::seg_rec& b = segs[i];
      if( (b.marker!=segs[k].marker) || (b.pos!=a.pos+4+a.len) || (b.len<=h) ) break;
      if( !S.get( b.pos+4, hdr[cur^1], h ) ) break;
      if( !gather_next( h, hdr[cur], a.len, hdr[cur^1], b.len ) ) break;
      cur ^= 1;
      q.at = b.pos+4+h; q.len = b.len-h;
      if( !out.room( q.len ) || !pc.add( q ) ) { f_err=1; return 0; }
      if( !S.get( q.at, out.p+out.n, q.len ) ) return 0;
      out.n += q.len;
    }
    return i-k;
  }

  // Shorten pc to the first n bytes of what it covers.
  static void trim( Vec<Piece>& pc, qword n ) {
    size_t i;
    for( i=0; (i<pc.n) && (n>0); i++ ) {
      if( qword(pc.p[i].len)>n ) pc.p[i].len = uint(n);
      n -= pc.p[i].len;
    }
    pc.n = i;
  }

  // An image that starts at byte o of segment k.  Returns where in the payload
  // to go on looking, or 0 if there is no image here.
  uint try_raw( uint k, uint o ) {
    const pjpg0::seg_rec& g = segs[k];
    Nest N;
    Vec<byte> buf;
    Src  M;
    uint h,ok,whole;
    qword beg,lim;

    memset( &N, 0, sizeof(N) );
    N.seg = k;
    beg = g.pos+4+o; lim = g.pos+4+g.len;
    tries++;
    ok = probe_nested( PR, S, beg, lim );
    whole = ok && (PR.f_eoi || (PR.end_pos<lim));
    if( ok ) take( N, S, beg );

    // Not all of it is here.  See if the segments after have the rest.
    h = whole ? 0 : gather_header( g.marker, pay, g.len );
    if( h && (o>=h) ) {
      buf.init();
      if( gather( k, h, o, buf, N.pc )>1 ) {
        M.init( buf.p, buf.n );
        if( probe_nested( PR, M, 0, buf.n ) && (PR.end_pos>lim-beg) && (PR.f_eoi || !ok) ) {
          free( N.segs );
          take( N, M, 0 );
          N.mem = buf.p;
          trim( N.pc, N.end );
          return add( N ) ? g.len : 0;
        }
      }
      buf.done(); N.pc.n = 0;
      if( f_err ) { free( N.segs ); N.pc.done(); return 0; }
    }
    if( !ok ) { N.pc.done(); return 0; }

    Piece q; q.at = beg; q.len = uint(N.end-beg);
    if( !N.pc.add( q ) ) { free( N.segs ); f_err=1; return 0; }
    return add( N ) ? o+q.len : 0;
  }

  // base64 text that starts at byte o of segment k, an APP1.
  uint try_b64( uint k, uint o ) {
    const pjpg0::seg_rec& g = segs[k];
    Nest N;
    Vec<byte> text,buf;
    Src  M;
    uint h;
    size_t n;

    memset( &N, 0, sizeof(N) );
    N.seg = k; N.b64 = 1;
    text.init(); buf.init();
    tries++;
    h = gather_header( g.marker, pay, g.len );
    if( (h!=XMPEXT_HDR) || (o<h) ) {
      Piece q; q.at = g.pos+4+o; q.len = g.len-o;
      if( !text.room( q.len ) || !N.pc.add( q ) ) f_err = 1;
      else { memcpy( text.p, pay+o, q.len ); text.n = q.len; }
    } else { N.form_ext = 1; gather( k, h, o, text, N.pc ); }

    n = f_err ? 0 : b64_decode( text.p, text.n, buf, N.form );
    if( n ) {
      M.init( buf.p, buf.n );
      // All of the text is one image, or it is not an image's text.
      if( PR.probe( M, 0, buf.n, 1 ) && PR.f_eoi && (PR.end_pos==buf.n) ) {
        take( N, M, 0 );
        N.mem = buf.p;
        trim( N.pc, n );
        text.done();
        return add( N ) ? (n<g.len-o ? o+uint(n) : g.len) : 0;
      }
    }
    text.done(); buf.done(); N.pc.done();
    return 0;
  }

  void init( const Src& _S, const pjpg0::seg_rec* _segs, uint _n ) {
    S = _S; segs = _segs; n_segs = _n;
    found.init(); tries = 0; f_err = 0;
  }

  // Find them all, in the order they lie in.  0 on an error that is not about
  // the data.
  uint run( void ) {
    uint k,o,n,exact[2];
    qword from;
    from = 0;                               // nothing before this is left to search
    for( k=0; k<n_segs; k++ ) {
      const pjpg0::seg_rec& g = segs[k];
      n = g.len;
      if( (n<4) || (g.pos+4+n<=from) || (n>sizeof(pay)) ) continue;
      if( !S.get( g.pos+4, pay, n ) ) continue;

      // Where the format says one starts.
      exact[0] = exact[1] = ~0u;
      if( (g.marker==M_APP0) && (n>6) && (memcmp( pay, "JFXX\0\x10", 6 )==0) ) exact[0] = 6;
      if( (g.th_pos>g.pos+4) && (g.th_pos<g.pos+4+n) ) exact[1] = uint(g.th_pos-g.pos-4);

      o = (from>g.pos+4) ? uint(from-g.pos-4) : 0;
      while( (o+3<n) && (tries<JD_NEST_TRIES) ) {
        uint r = 0;
        if( pay[o]==0xFF ) {
          if( (pay[o+1]==0xD8) && ((pay[o+2]==0xFF) || (o==exact[0]) || (o==exact[1])) ) r = try_raw( k, o );
        } else if( (pay[o]=='/') && (pay[o+1]=='9') && (pay[o+2]=='j') && (pay[o+3]=='/') &&
                   (g.marker==M_APP1) && (o>=2) && ((pay[o-1]=='>') || ((pay[o-1]=='"') && (pay[o-2]=='='))) ) {
          r = try_b64( k, o );
        }
        if( f_err ) return 0;
        o = r ? r : o+1;
        if( r ) {
          const Vec<Piece>& pc = found.p[found.n-1].pc;
          from = pc.p[pc.n-1].at + pc.p[pc.n-1].len;
        }
      }
    }
    return 1;
  }

  void done( void ) {
    size_t i;
    for( i=0; i<found.n; i++ ) nest_free( found.p[i] );
    found.done();
  }
};

//=============================================================================
// Lifting the images out of the one that carried them.
//
// What is left behind has to be a JPEG still, and one whose metadata is no worse
// for it.  A decoder only needs the segment lengths to be right; what else needs
// care depends on the carrier:
//
//   JFXX APP0        the segment is nothing but the thumbnail, so all of it goes.
//   Photoshop APP13  the 8BIM resource that wraps it goes with it, or the next
//                    resource would not be found.
//   Exif             the thumbnail is cut out and the IFD's length tag zeroed,
//                    which is exactly what an Exif block with no thumbnail looks
//                    like.  But everything in a TIFF is found by its offset, and
//                    cameras do put things behind a thumbnail.  If anything but
//                    padding is, the image's bytes become zeroes instead, and
//                    nothing moves.
//   Extended XMP     every part of it says where it goes in the whole, so here
//                    too nothing moves: the text becomes spaces.
//   a segment that only continues an image from the one before
//                    has nothing else in it, so all of it goes.
//   anything else    the image is cut out and the segment made shorter.
//
// Each change is an edit: some bytes of the image, and what the file has in
// their place.  Undoing them in order gives the original back whatever they
// were, so nothing here can cost a byte of it -- only the usefulness of what is
// left behind is at stake.
//=============================================================================

struct Edit {
  qword at, len;         // the bytes of the image it replaces
  uint  drop;            // how many the file has there instead
  byte  neu[4];          // those, if there are at most 4 of them
  int   fill;            // or this one repeated, if it is not -1
  uint  nest;            // the image whose bytes these are, or ~0 for bytes that
                         // go into the metainfo as they are
  qword off;             // and where in it (in its text, if it is that)
};

struct Planner {
  Vec<Edit> ed;
  uint f_err;

  void add( qword at, qword len, uint drop, int fill, uint nest, qword off, const byte* neu=0 ) {
    Edit e;
    if( len==0 ) return;
    memset( &e, 0, sizeof(e) );
    e.at = at; e.len = len; e.drop = drop; e.fill = fill; e.nest = nest; e.off = off;
    if( neu ) memcpy( e.neu, neu, drop );
    if( !ed.add( e ) ) f_err = 1;
  }

  // The 8BIM resource whose data holds byte o: [r0,r1) of the payload, or 0 if
  // there is none or it does not end in this segment.
  static uint ps_resource( const byte* p, uint n, uint o, uint& r0, uint& r1 ) {
    uint q,h,l;
    for( q=PS3_HDR; q+12<=n; q=r1 ) {
      if( memcmp( p+q, "8BIM", 4 )!=0 ) return 0;
      h = 6 + ((1+uint(p[q+6])+1)&~1u);           // type, id, and an even-sized name
      if( q+h+4>n ) return 0;
      l = be32( p+q+h );
      h += 4;
      if( l>n-q-h ) return 0;
      r0 = q; r1 = q+h+l;
      if( (l&1) && (r1<n) ) r1++;
      if( o<r1 ) return o>=q+h;
    }
    return 0;
  }

  // [o0,o1) of a segment's payload holds the image nest from byte off of it on;
  // first says that it starts here.
  struct Part { uint nest, o0, o1; qword off; uint first; };

  // The edits in segment g, whose payload is pay, for the n parts it holds.
  void segment( const pjpg0::seg_rec& g, const Nest* nest, const Part* pt, uint n, const byte* pay ) {
    uint  cut,i,j,k,live,r0,r1,newlen;
    qword pb,pe;
    byte  b[4];

    pb = g.pos+4; pe = pb+g.len;

    // All of it goes?
    if( n==1 ) {
      const Part& p = pt[0];
      if( (p.first && (g.marker==M_APP0) && (p.o0==6) && (memcmp( pay, "JFXX", 5 )==0)) ||
          (!p.first && !nest[p.nest].form_ext && (p.o1==g.len)) ) {
        add( g.pos, 4+p.o0, 0, -1, ~0u, 0 );
        add( pb+p.o0, p.o1-p.o0, 0, -1, p.nest, p.off );
        add( pb+p.o1, g.len-p.o1, 0, -1, ~0u, 0 );
        return;
      }
    }

    cut = 0;
    for( i=0; i<n; i++ ) {
      const Part& p = pt[i];
      const uint  l = p.o1-p.o0;

      if( nest[p.nest].b64 && nest[p.nest].form_ext ) {
        add( pb+p.o0, l, l, ' ', p.nest, p.off );
        continue;
      }

      if( (g.marker==M_APP1) && (memcmp( pay, "Exif", 5 )==0) ) {
        live = 0;
        for( j=p.o1,k=i+1; (j<g.len) && !live; ) {
          if( (k<n) && (j==pt[k].o0) ) { j = pt[k++].o1; continue; }
          live = (pay[j]!=0) && (pay[j]!=0xFF);
          j++;
        }
        if( live ) { add( pb+p.o0, l, l, 0, p.nest, p.off ); continue; }
      }

      r0 = p.o0; r1 = p.o1;
      if( (g.marker==M_APP13) && p.first && (g.len>PS3_HDR) && (memcmp( pay, "Photoshop 3.0", PS3_HDR )==0) ) {
        if( !ps_resource( pay, g.len, p.o0, r0, r1 ) || (r1<p.o1) ||
            (i && (pt[i-1].o1>r0)) || ((i+1<n) && (pt[i+1].o0<r1)) ) { r0 = p.o0; r1 = p.o1; }
      }
      add( pb+r0, p.o0-r0, 0, -1, ~0u, 0 );
      add( pb+p.o0, l, 0, -1, p.nest, p.off );
      add( pb+p.o1, r1-p.o1, 0, -1, ~0u, 0 );
      cut += r1-r0;
    }

    if( cut ) {
      newlen = 2+g.len-cut;
      b[0] = byte(newlen>>8); b[1] = byte(newlen);
      add( g.pos+2, 2, 2, -1, ~0u, 0, b );
    }

    // An IFD that still claims a thumbnail of N bytes, with the bytes gone, is
    // not an Exif block any reader should have to make sense of.  Zeroing the
    // length is how a file with no thumbnail says so.  A SHORT value lives in
    // the first two bytes of the same four, so zeroing all four covers both
    // formats.  The tag is about the image that starts where it says or, if
    // there is something in front, shortly after.
    if( g.th_pos && (g.th_fix>=pb) && (g.th_fix+4<=pe) ) {
      for( i=0; i<n; i++ ) {
        if( (pb+pt[i].o0>=g.th_pos) && (pb+pt[i].o0<g.th_pos+g.th_len) ) break;
      }
      for( j=0; (i<n) && (j<n); j++ ) {      // not if the tag itself went
        if( (g.th_fix+4>pb+pt[j].o0) && (g.th_fix<pb+pt[j].o1) ) i = n;
      }
      if( i<n ) { memset( b, 0, 4 ); add( g.th_fix, 4, 4, -1, ~0u, 0, b ); }
    }
  }

  static int by_place( const void* x, const void* y ) {
    qword a = ((const Edit*)x)->at, b = ((const Edit*)y)->at;
    return a<b ? -1 : a>b;
  }

  // Every edit that lifting these images out takes, in order.
  uint run( Src& S, const pjpg0::seg_rec* segs, uint n_segs, const Nest* nest, size_t n, byte* pay ) {
    Vec<Part> pt;
    Part   p;
    size_t i,j;                       // the image, and its piece, still to be placed
    qword  off;                       // where in it that piece starts
    uint   k;

    ed.init(); pt.init(); f_err = 0;
    i = j = 0; off = 0;
    // The pieces are in order and so are the segments: one pass over both.
    for( k=0; (k<n_segs) && (i<n) && !f_err; k++ ) {
      const pjpg0::seg_rec& g = segs[k];
      pt.n = 0;
      while( (i<n) && (nest[i].pc.p[j].at < g.pos+4+g.len) ) {
        const Piece& q = nest[i].pc.p[j];
        p.nest = uint(i); p.o0 = uint(q.at-g.pos-4); p.o1 = p.o0+q.len;
        p.off = off; p.first = (j==0);
        if( !pt.add( p ) ) { f_err=1; break; }
        off += q.len;
        if( ++j==nest[i].pc.n ) { i++; j = 0; off = 0; }
      }
      if( pt.n==0 ) continue;
      if( !S.get( g.pos+4, pay, g.len ) ) f_err = 1;
      else segment( g, nest, pt.p, uint(pt.n), pay );
    }
    pt.done();
    if( i<n ) f_err = 1;
    if( !f_err ) qsort( ed.p, ed.n, sizeof(Edit), by_place );
    return !f_err;
  }
};

//=============================================================================

struct Opts {
  uint  f_entropy;   // -s clears: skip the entropy-coded scans
  uint  f_relaxed;   // -r sets:   accept damaged entropy data
  uint  f_tail;      // -t sets:   accept a final image the stream cut short
  qword min_size;    // -m N
  qword sof_limit;   // -L N
  uint  siglen;      // 3 = anchor on FF D8 FF, 2 = FF D8
  uint  f_nothumb;   // -n: leave nested images inside the images that carry them
};

static Finder FI;

static uint fail_mem( void ) { fprintf( stderr, "jpegdet: out of memory\n" ); return 0; }

// What a pass over the bytes of an image does with them.  The hash is of the
// original stream, so it takes everything that is read; the file and the
// metainfo take what is theirs.
static uint pass( Src& S, qword from, qword to, FILE* g, Fnv* h ) {
  uint n;
  while( from<to ) {
    n = uint( (to-from < qword(sizeof(copybuf))) ? to-from : qword(sizeof(copybuf)) );
    if( !S.get( from, copybuf, n ) ) return 0;
    if( h ) h->add( copybuf, n );
    if( g ) if( fwrite( copybuf, 1, n, g )!=n ) { f_wrerr=1; return 0; }
    from += n;
  }
  return 1;
}

// Write the image at [beg,end) to g with the edits made.
static uint write_edited( Src& S, qword beg, qword end, const Edit* ed, size_t n, FILE* g, Fnv* h ) {
  size_t i;
  uint   k;
  qword  p = beg;
  for( i=0; i<n; i++ ) {
    const Edit& e = ed[i];
    if( !pass( S, p, e.at, g, h ) ) return 0;
    if( h && !pass( S, e.at, e.at+e.len, 0, h ) ) return 0;
    for( k=0; k<e.drop; k++ ) putc( e.fill>=0 ? e.fill : e.neu[k], g );
    p = e.at+e.len;
  }
  return pass( S, p, end, g, h );
}

// What goes back in place of [off,off+len) of nested image N, which is idx.
static void put_piece( FILE* g, const Nest& N, uint idx, qword off, qword len ) {
  putc( N.b64 ? JDE_B64 : JDE_RAW, g );
  put_u32( g, idx );
  put_u64( g, off );
  put_u64( g, len );
  if( N.b64 ) { put_u32( g, N.form.line ); putc( N.form.eol, g ); putc( N.form.pad, g ); }
}

// Write one image out as <prefix>NNNNNNNN.jpg with the images inside it lifted
// into files of their own, and its definition into the metainfo.  A nested
// image's definition is written before the definition of the one that carried
// it, so reading the metainfo forwards resolves every reference as it is met.
//
// N is what was found: the image's extent, and the segments to look for more in.
static uint emit_image( Nest& N, const char* prefix, FILE* g, uint depth, uint* next_idx, Fnv* h,
                        const Opts& O, uint tag, uint* out_index ) {
  char      name[1024];
  FILE*     gj;
  Vec<Nest> sub;
  Vec<uint> kid;
  Planner   pl;
  size_t    i;
  uint      ok,cidx,k;
  qword     file_len;

  cidx = (*next_idx)++;
  sub.init(); kid.init(); pl.ed.init();
  ok = 1; gj = 0;

  if( !O.f_nothumb && (depth < JD_MAX_TDEPTH) ) {
    FI.init( N.S, N.segs, N.n_segs );
    ok = FI.run();
    sub = FI.found;                   // FI is about to be used one level down
    if( (FI.tries>=JD_NEST_TRIES) && f_verbose )
      printf( "          %08X  too many false starts in its segments, some not looked at\n", cidx );
    if( ok && sub.n ) ok = pl.run( N.S, N.segs, N.n_segs, sub.p, sub.n, FI.pay );
    if( !ok ) { fail_mem(); goto out; }
    for( i=0; i<sub.n; i++ ) {
      ok = 0;
      if( !emit_image( sub.p[i], prefix, g, depth+1, next_idx, 0, O, JDR_CHILD, &k ) ) goto out;
      if( !kid.add( k ) ) { fail_mem(); goto out; }
      ok = 1;
    }
  }
  ok = 0;

  // --- the image file ------------------------------------------------------
  if( snprintf( name, sizeof(name), "%s%08X.jpg", prefix, cidx )>=int(sizeof(name)) ) {
    fprintf( stderr, "jpegdet: prefix too long\n" ); goto out;
  }
  gj = fopen( name, "wb" );
  if( gj==0 ) { fprintf( stderr, "jpegdet: cannot write %s\n", name ); goto out; }

  f_wrerr = 0;
  if( !write_edited( N.S, N.beg, N.end, pl.ed.p, pl.ed.n, gj, h ) ) {
    fprintf( stderr, f_wrerr ? "jpegdet: write error on %s\n"
                             : "jpegdet: short read while writing %s\n", name );
    fclose(gj); goto out;
  }
  if( N.flags & JDF_ADDED_EOI ) { putc( 0xFF, gj ); putc( 0xD9, gj ); }
  if( !close_ok( gj ) ) { fprintf( stderr, "jpegdet: write error on %s\n", name ); goto out; }

  // --- its definition ------------------------------------------------------
  file_len = N.end-N.beg;
  for( i=0; i<pl.ed.n; i++ ) file_len = file_len - pl.ed.p[i].len + pl.ed.p[i].drop;
  putc( tag, g );
  put_u32( g, cidx );
  put_u64( g, file_len );
  put_u32( g, N.add_len );
  put_u32( g, N.flags );
  put_u64( g, N.end-N.beg );
  put_u32( g, uint(pl.ed.n) );
  for( i=0; i<pl.ed.n; i++ ) {
    const Edit& e = pl.ed.p[i];
    put_u64( g, e.at-N.beg );
    put_u32( g, e.drop );
    if( e.nest==~0u ) {
      putc( JDE_LIT, g );
      put_u32( g, uint(e.len) );
      if( !pass( N.S, e.at, e.at+e.len, g, 0 ) ) {
        fprintf( stderr, f_wrerr ? "jpegdet: write error on the metainfo file\n"
                                 : "jpegdet: short read in image %08X\n", cidx );
        goto out;
      }
      continue;
    }
    put_piece( g, sub.p[e.nest], kid.p[e.nest], e.off, e.len );
  }

  if( f_verbose && (tag==JDR_CHILD) )
    printf( "          %08X  %s %10llu bytes%s%s%s%s%s%s\n", cidx,
            depth>1 ? "nested in it" : "nested image", (unsigned long long)(N.end-N.beg),
            N.b64 ? "  [base64]" : "", N.pc.n>1 ? "  [from several segments]" : "",
            (N.flags & JDF_ADDED_EOI) ? "  [EOI added]"    : "",
            (N.flags & JDF_BAD_SCAN)  ? "  [damaged scan]" : "",
            (N.flags & JDF_NONCONF)   ? "  [nonconforming]": "",
            sub.n ? "  (and its own)" : "" );

  *out_index = cidx;
  ok = 1;

out:
  for( i=0; i<sub.n; i++ ) nest_free( sub.p[i] );
  sub.done(); kid.done(); pl.ed.done();
  return ok;
}

// The images inside a candidate that was turned down.  A damaged photograph
// still has a good thumbnail, and most of those need nothing special: the scan
// goes on into the candidate and comes across them.  There are two kinds that it
// cannot take on its own.
//
//  * One cut short by the end of its segment, which has no other sign of where
//    it ends.  limit() remembers where the last such candidate's segments were.
//  * One that is not there as such -- base64 text, or in pieces with segment
//    headers between them.  These are looked for right away, and held until the
//    scan gets to them, because what comes before them in the stream has to be
//    written first, and may turn out to be an image that has them inside.
enum { JD_ORPHAN_WORK = 16 };

struct Orphans {
  pjpg0::seg_rec* p;                // for limit()
  uint n;

  struct Wait {                     // an image that was found
    Nest  N;
    uint  f_def, idx;               // it has been written out, and as what
  };
  struct Part { qword at,off; uint len,w; };
  Vec<Wait> wt;
  Vec<Part> pt;                     // what is still to come, in order
  size_t    head;
  qword     n_seen;                 // bytes of segments looked through

  void init( void ) { p=0; n=0; wt.init(); pt.init(); head=0; n_seen=0; }

  void done( void ) {
    free( p ); p = 0; n = 0;
    drop();
    wt.done(); pt.done();
  }

  void drop( void ) {
    size_t i;
    for( i=0; i<wt.n; i++ ) nest_free( wt.p[i].N );
    wt.n = 0; pt.n = 0; head = 0;
  }

  static int by_place( const void* x, const void* y ) {
    const Part *a=(const Part*)x, *b=(const Part*)y;
    return (a->at>b->at) - (a->at<b->at);
  }

  // Is [at,at+len) clear of what is waiting already?
  uint is_free( qword at, uint len ) {
    size_t i;
    for( i=head; (i<pt.n) && (pt.p[i].at<at+len); i++ )
      if( pt.p[i].at+pt.p[i].len>at ) return 0;
    return 1;
  }

  // The candidate at s, that PR has just turned down.  Returns 0 out of memory.
  uint take( Src& S, qword s ) {
    pjpg0::seg_rec* q;
    uint   m,ok,f_sof;
    size_t i,j;
    Wait   w;
    Part   t;

    f_sof = PR.P.saw_SOF;
    m = PR.take_segs( q );
    // Only what was read, and only so often: a segment is at most 64 KB, but a
    // stream of nothing but false starts can put a great many over each other.
    // Real data does not come near this limit.
    while( m && (q[m-1].pos+4+q[m-1].len>PR.rd) ) m--;
    for( i=0; i<m; i++ ) n_seen += q[i].len;
    if( (m==0) || (n_seen>qword(JD_ORPHAN_WORK)*(s+(1<<20))) ) { free( q ); return 1; }

    if( head==pt.n ) drop();
    FI.init( S, q, m );
    ok = FI.run();
    for( i=0; i<FI.found.n; i++ ) {
      Nest& N = FI.found.p[i];
      uint take_it = ok && (N.b64 || (N.pc.n>1));
      for( j=0; take_it && (j<N.pc.n); j++ ) take_it = is_free( N.pc.p[j].at, N.pc.p[j].len );
      if( !take_it ) { nest_free( N ); continue; }
      w.N = N; w.f_def = 0; w.idx = 0;
      if( !wt.add( w ) ) { nest_free( N ); ok = 0; continue; }
      t.off = 0; t.w = uint(wt.n-1);
      for( j=0; j<N.pc.n; j++ ) {
        t.at = N.pc.p[j].at; t.len = N.pc.p[j].len;
        if( !pt.add( t ) ) { ok = 0; break; }
        t.off += t.len;
      }
      if( ok ) qsort( pt.p+head, pt.n-head, sizeof(Part), by_place );
    }
    FI.found.done();

    if( f_sof ) { free( p ); p = q; n = m; } else free( q );
    if( !ok ) fail_mem();
    return ok;
  }

  // The end of the segment whose payload s is in, or 0.
  qword limit( qword s ) {
    uint a,b,m;
    for( a=0,b=n; a<b; ) {                    // they are in order
      m = (a+b)/2;
      if( p[m].pos+4+p[m].len<=s ) a = m+1; else b = m;
    }
    return ((a<n) && (p[a].pos+4<=s)) ? p[a].pos+4+p[a].len : 0;
  }
};

// The stream between what has been written and what comes next, hashed and stored
// inline in the metainfo.
static uint put_gap( Src& S, qword from, qword to, FILE* g, Fnv* h, uint idx ) {
  putc( JDR_IMAGE, g );
  put_u64( g, to-from );
  f_wrerr = 0;
  if( pass( S, from, to, g, h ) ) return 1;
  fprintf( stderr, f_wrerr ? "jpegdet: write error on the metainfo file\n"
                           : "jpegdet: short read on the gap before image %u\n", idx );
  return 0;
}

// Two characters of a file name that are the same for the system.
static uint same_char( char a, char b ) {
#ifdef _WIN32
  if( a=='\\' ) a = '/';
  if( b=='\\' ) b = '/';
  if( (a>='A') && (a<='Z') ) a = char(a+32);
  if( (b>='A') && (b<='Z') ) b = char(b+32);
#endif
  return a==b;
}

// Is it what one of the files that go with the prefix is called?  To write there
// would destroy it while it is read, as when a file that "c" made is given to
// "c" again with the prefix it was made with.
static uint is_ours( const char* name, const char* prefix ) {
  const char* t; uint i;
  for( ; *prefix; prefix++,name++ ) if( !same_char( *prefix, *name ) ) return 0;
  t = ".jdm";
  if( *name!='.' ) {
    for( i=0; i<8; i++,name++ ) if( !(((*name>='0') && (*name<='9')) || ((*name>='A') && (*name<='F')) || ((*name>='a') && (*name<='f'))) ) return 0;
    t = ".jpg";
  }
  for( ; *t && same_char( *t, *name ); t++,name++ );
  return (*t==0) && (*name==0);
}

static int cmd_c( const char* inpname, const char* prefix, const Opts& O ) {
  char name[1024];
  FILE *f,*g;
  qword file_size, pos, committed, s, e, gap, n_gap, n_img, lim;
  uint idx, n_top, ok, this_idx;
  Src  S;
  Nest N;
  Orphans R;
  Fnv H;
  const char* why;

  if( is_ours( inpname, prefix ) ) {
    fprintf( stderr, "jpegdet: %s would be written over, as one of the files of this prefix; use another one\n", inpname );
    return 2;
  }
  f = fopen( inpname, "rb" );
  if( f==0 ) { fprintf( stderr, "jpegdet: cannot read %s\n", inpname ); return 2; }
  file_size = file_size_of( f );
  if( file_size==~qword(0) ) {
    fprintf( stderr, "jpegdet: %s is not seekable, so its images cannot be located\n", inpname );
    fclose(f); return 2;
  }

  if( snprintf( name, sizeof(name), "%s.jdm", prefix )>=int(sizeof(name)) ) {
    fprintf( stderr, "jpegdet: prefix too long\n" ); fclose(f); return 2;
  }
  g = fopen( name, "wb" );
  if( g==0 ) { fprintf( stderr, "jpegdet: cannot write %s\n", name ); fclose(f); return 2; }

  fwrite( JDM_MAGIC, 1, 8, g );
  put_u32( g, JDM_VERSION );

  PR.init();
  PR.f_segs    = !O.f_nothumb;
  PR.f_entropy = O.f_entropy;
  PR.f_relaxed = O.f_relaxed;
  PR.f_tail    = O.f_tail;
  if( O.sof_limit ) PR.sof_limit = O.sof_limit;
  S.init( f, file_size );
  SC.init( f, O.siglen );
  H.init();
  R.init();
  f_wrerr = 0;

  pos = 0; committed = 0; idx = 0; n_top = 0; n_gap = 0; n_img = 0;

  while(1) {
    s = SC.find( pos, file_size );

    // A piece of an image inside a candidate that was turned down comes first.
    if( (R.head<R.pt.n) && (R.pt.p[R.head].at<=s) ) {
      const Orphans::Part  t = R.pt.p[R.head++];
      Orphans::Wait& w = R.wt.p[t.w];
      if( t.at<committed ) continue;          // it is in an image after all
      if( !put_gap( S, committed, t.at, g, &H, idx ) ) goto fail;
      n_gap += t.at-committed;
      if( !w.f_def ) {
        if( !emit_image( w.N, prefix, g, 1, &idx, 0, O, JDR_CHILD, &w.idx ) ) goto fail;
        w.f_def = 1;
      }
      putc( JDR_PIECE, g );
      put_piece( g, w.N, w.idx, t.off, t.len );
      if( !pass( S, t.at, t.at+t.len, 0, &H ) ) {
        fprintf( stderr, "jpegdet: short read in image %08X\n", w.idx ); goto fail;
      }
      n_img += t.len;
      committed = t.at+t.len;
      if( pos<committed ) pos = committed;
      continue;
    }
    if( s==~qword(0) ) break;

    ok = PR.probe( S, s, file_size );
    lim = 0;
    if( !ok && ((lim=R.limit(s))!=0) ) {
      why = PR.why;
      ok = probe_nested( PR, S, s, lim );
      if( !ok ) PR.why = why;
    }
    e  = PR.end_pos;

    // Too small to be worth carving, the same guard rawdet applies with
    // blk_minsize: a handful of bytes that happen to parse is noise, and every
    // one of them would cost a file.
    if( ok && (e-s < O.min_size) ) { ok = 0; PR.why = "shorter than the minimum size"; }

    if( !ok ) {
      if( f_verbose )
        printf( "          %12llu    rejected: %s\n",
                (unsigned long long)s, PR.why[0] ? PR.why : "not a JPEG" );
      if( !O.f_nothumb && !R.take( S, s ) ) goto fail;
      pos = s+2;
      continue;
    }

    // --- a match ----------------------------------------------------------
    // The probe object is about to be reused on what is inside this image, so
    // take what it found before stepping down.
    memset( &N, 0, sizeof(N) );
    FI.take( N, S, s );
    N.flags &= ~uint(JDF_THUMB);

    // The gap goes out before the image's own record, and so before the records
    // of what comes out of it -- but those carry no gap of their own, so the
    // literal data still reaches "d" in stream order.
    if( !put_gap( S, committed, s, g, &H, idx ) ) { nest_free( N ); goto fail; }
    n_gap += s-committed;

    ok = emit_image( N, prefix, g, 0, &idx, &H, O, JDR_IMAGE_DEF, &this_idx );
    nest_free( N );
    if( !ok ) goto fail;

    if( f_verbose ) {
      printf( "%08X  %12llu .. %-12llu  %10llu bytes%s%s%s%s\n", this_idx,
              (unsigned long long)s, (unsigned long long)e,
              (unsigned long long)(e-s),
              (N.flags & JDF_ADDED_EOI) ? "  [EOI added]"   : "",
              (N.flags & JDF_BAD_SCAN)  ? "  [damaged scan]": "",
              (N.flags & JDF_NONCONF)   ? "  [nonconforming]": "",
              (N.flags & JDF_MULTI_SOI) ? "  [cut at the next image]" : "" );
    }

    n_img += e-s;      // emit_image allocated the indices, this one and those inside it
    n_top++;
    committed = e;
    pos = e;
  }

  // Everything after the last image.
  gap = file_size-committed;
  putc( JDR_END, g );
  put_u64( g, gap );
  f_wrerr = 0;
  if( !pass( S, committed, file_size, g, &H ) ) {
    fprintf( stderr, f_wrerr ? "jpegdet: write error on the metainfo file\n"
                             : "jpegdet: short read on the trailing data\n" );
    goto fail;
  }
  n_gap += gap;
  put_u64( g, file_size );
  put_u64( g, H.h );
  fwrite( JDM_END, 1, 6, g );

  R.done();
  free( PR.P.segs ); PR.P.segs = 0; PR.P.segs_cap = 0;
  fclose( f );
  if( !close_ok( g ) ) { fprintf( stderr, "jpegdet: write error on the metainfo file\n" ); return 2; }

  if( idx > n_top )
    printf( "%u image(s) and %u nested image(s), %llu image byte(s), %llu literal byte(s), %llu total\n",
            n_top, idx-n_top, (unsigned long long)n_img, (unsigned long long)n_gap,
            (unsigned long long)file_size );
  else
    printf( "%u image(s), %llu image byte(s), %llu literal byte(s), %llu total\n",
            n_top, (unsigned long long)n_img, (unsigned long long)n_gap,
            (unsigned long long)file_size );

  return 0;

fail:
  R.done();
  fclose( g ); fclose( f );
  return 2;
}

//=============================================================================
// d: restore
//
// Reassembly is the mirror of emit_image: an image's file holds it with the
// images inside it taken out, and its definition is the list of edits that did
// that.  Undoing them means walking the file, stopping at each recorded offset
// to skip what "c" put there and to write what was there before -- bytes the
// metainfo has, or another image's, which is the same walk again one level down.
// A nested image is put together in memory, since the pieces of it that go back
// are not always the whole; the one they all end up in goes straight out.
//=============================================================================

struct REdit {
  qword at, off, len;
  uint  drop;
  uint  kind;                 // JDE_*
  uint  child;
  B64Form form;
  byte* lit;
};

struct RDef {
  uint   used;
  qword  file_len;
  uint   add_len, flags;
  qword  orig_len;
  uint   n_edits;
  REdit* ed;
};

static RDef*  rdef;
static uint   n_rdef;

static uint rdef_room( uint idx ) {
  uint want;
  RDef* p;
  if( idx < n_rdef ) return 1;
  if( idx > 0x00FFFFFF ) return 0;                 // an index that size is corruption
  want = idx + idx/2 + 64;
  p = (RDef*)realloc( rdef, want*sizeof(RDef) );
  if( p==0 ) return 0;
  rdef = p;
  memset( rdef+n_rdef, 0, (want-n_rdef)*sizeof(RDef) );
  n_rdef = want;
  return 1;
}

static void rdef_drop( RDef& D ) {
  uint k;
  for( k=0; D.ed && (k<D.n_edits); k++ ) free( D.ed[k].lit );
  free( D.ed );
  D.ed = 0; D.n_edits = 0;
}

static void rdef_free( void ) {
  uint i;
  for( i=0; i<n_rdef; i++ ) rdef_drop( rdef[i] );
  free( rdef ); rdef = 0; n_rdef = 0;
}

// Read len bytes of the metainfo into a fresh block.  Zero length is a null
// pointer, not a zero-byte allocation, so the free path stays uniform.  The
// block grows with what is there to be read, so a corrupt length costs nothing.
static byte* get_blob( FILE* f, uint len ) {
  Vec<byte> v;
  uint n;
  v.init();
  while( v.n<len ) {
    n = uint( (len-v.n < (1u<<20)) ? len-v.n : (1u<<20) );
    if( !v.room(n) || (fread( v.p+v.n, 1, n, f )!=n) ) { f_bad=1; v.done(); return 0; }
    v.n += n;
  }
  return v.p;
}

// A nested image an edit refers to has to be defined already.
static uint child_ok( const REdit& E ) {
  const RDef* C;
  if( (E.child >= n_rdef) || !rdef[E.child].used ) return 0;
  C = &rdef[E.child];
  if( E.kind==JDE_RAW ) return (E.off<=C->orig_len) && (E.len<=C->orig_len-E.off);
  return E.form.eol < uint(DIM(b64_eol));
}

static uint add_edit( Vec<REdit>& v, qword at, uint drop, qword len ) {
  REdit E;
  if( (len==0) && (drop==0) ) return 1;
  memset( &E, 0, sizeof(E) );
  E.at = at; E.drop = drop; E.kind = JDE_LIT; E.len = len;
  return v.add( E );
}

// One thumbnail of a version 2 definition: a list of patched bytes, then a span
// that was cut out, with a thumbnail somewhere in the middle of it.
static uint read_thumb_v2( FILE* f, Vec<REdit>& v ) {
  REdit T[3];
  uint  i,n,l;
  qword at;

  memset( T, 0, sizeof(T) );
  at = get_u64( f );
  T[0].at = at;  T[0].kind = JDE_LIT; l = get_u32( f );  if( f_bad ) return 0;
  T[0].len = l;  T[0].lit = get_blob( f, l );            if( f_bad ) return 0;
  T[1].at = at+l; T[1].kind = JDE_RAW;
  T[1].child = get_u32( f );
  T[1].len   = get_u64( f );
  T[2].at = T[1].at+T[1].len; T[2].kind = JDE_LIT; l = get_u32( f );
  if( !f_bad ) { T[2].len = l; T[2].lit = get_blob( f, l ); }
  if( f_bad ) { free( T[0].lit ); return 0; }

  n = get_u32( f );
  if( f_bad || (n>2) ) { free( T[0].lit ); free( T[2].lit ); return 0; }
  for( i=0; i<n; i++ ) {
    at = get_u64( f ); l = get_u32( f );
    if( f_bad || (l>8) || !add_edit( v, at, l, l ) ) { free( T[0].lit ); free( T[2].lit ); return 0; }
    if( l ) v.p[v.n-1].lit = get_blob( f, l );
  }
  for( i=0; i<3; i++ ) {
    if( T[i].len==0 ) { free( T[i].lit ); continue; }
    if( !v.add( T[i] ) ) { for( ; i<3; i++ ) free( T[i].lit ); return 0; }
  }
  return !f_bad;
}

// The kind of a replacement, and it.
static uint read_what( FILE* f, REdit& E ) {
  E.kind = uint( getc(f) );
  if( E.kind==JDE_LIT ) {
    E.len = get_u32( f );  if( f_bad ) return 0;
    E.lit = get_blob( f, uint(E.len) );
  } else if( (E.kind==JDE_RAW) || (E.kind==JDE_B64) ) {
    E.child = get_u32( f );
    E.off   = get_u64( f );
    E.len   = get_u64( f );
    if( E.kind==JDE_B64 ) { E.form.line = get_u32( f ); E.form.eol = byte(getc(f)); E.form.pad = byte(getc(f)); }
  } else { if( E.kind==uint(EOF) ) f_bad=1; return 0; }
  return !f_bad;
}

static uint read_edit( FILE* f, Vec<REdit>& v ) {
  REdit E;
  memset( &E, 0, sizeof(E) );
  E.at   = get_u64( f );
  E.drop = get_u32( f );
  if( !read_what( f, E ) || !v.add( E ) ) { free( E.lit ); return 0; }
  return 1;
}

// One image definition, as written by emit_image.
static uint read_def( FILE* f, uint version, uint* out_index ) {
  uint  idx,i,n,ok;
  RDef* D;
  Vec<REdit> v;
  qword p;

  idx = get_u32( f );
  if( f_bad || !rdef_room( idx ) ) return 0;
  D = &rdef[idx];
  if( D->used ) return 0;                          // the same index defined twice

  D->file_len = get_u64( f );
  D->add_len  = get_u32( f );
  D->flags    = get_u32( f );
  D->orig_len = get_u64( f );
  n = get_u32( f );
  if( f_bad ) return 0;

  v.init(); ok = 1;
  for( i=0; ok && (i<n); i++ ) ok = (version<3) ? read_thumb_v2( f, v ) : read_edit( f, v );

  // They have to be in order, apart, and about images that are there.
  p = 0;
  for( i=0; ok && (i<v.n); i++ ) {
    const REdit& E = v.p[i];
    if( (E.at<p) || (E.at>D->orig_len) || (E.len>D->orig_len-E.at) ) ok = 0;
    else if( (E.kind!=JDE_LIT) && !child_ok( E ) ) ok = 0;
    p = E.at+E.len;
  }
  D->ed = v.p; D->n_edits = uint(v.n);
  if( !ok ) return 0;

  D->used = 1;
  *out_index = idx;
  return 1;
}

// Where reassembled bytes go: the output and its hash, or memory.
struct Sink {
  FILE* g;
  Fnv*  h;
  Vec<byte>* m;
  uint put( const byte* p, size_t n ) {
    if( n==0 ) return 1;
    if( m ) {
      if( !m->room(n) ) { fail_mem(); return 0; }
      memcpy( m->p+m->n, p, n ); m->n += n;
      return 1;
    }
    h->add( p, uint(n) );
    if( fwrite( p, 1, n, g )!=n ) { f_wrerr=1; return 0; }
    return 1;
  }
};

// The next n bytes of fj to out.  Returns 0 short.
static uint copy_file( FILE* fj, qword n, Sink& out ) {
  uint want;
  while( n>0 ) {
    want = uint( (n < qword(sizeof(copybuf))) ? n : qword(sizeof(copybuf)) );
    if( fread( copybuf, 1, want, fj )!=want ) return 0;
    if( !out.put( copybuf, want ) ) return 0;
    n -= want;
  }
  return 1;
}

static uint assemble( const char* prefix, uint idx, Sink& out, uint depth );

// The nested image that is being put back, whole, and its base64 text.  Its
// pieces come one after another, so holding one is enough.
struct KidBuf {
  Vec<byte> kid,text;
  uint      idx, f_text;
  B64Form   form;

  void init( void ) { kid.init(); text.init(); idx=~0u; f_text=0; memset( &form, 0, sizeof(form) ); }
  void done( void ) { kid.done(); text.done(); }

  // Returns 0 if it cannot be done, having said why, and 2 if E asks for more
  // than there is.
  uint put( const char* prefix, const REdit& E, Sink& out, uint depth ) {
    Sink km;
    if( idx!=E.child ) {
      kid.n = 0; km.g = 0; km.h = 0; km.m = &kid;
      idx = ~0u; f_text = 0;
      if( !assemble( prefix, E.child, km, depth ) ) return 0;
      idx = E.child;
    }
    if( (E.kind==JDE_B64) && (!f_text || memcmp( &form, &E.form, sizeof(form) )) ) {
      form = E.form; f_text = 1;
      if( !b64_encode( kid.p, kid.n, form, text ) ) { fail_mem(); return 0; }
    }
    const Vec<byte>& t = (E.kind==JDE_B64) ? text : kid;
    if( (E.off>t.n) || (E.len>t.n-E.off) ) return 2;
    return out.put( t.p+E.off, size_t(E.len) );
  }
};

// Write image `idx`'s original bytes to out.
static uint assemble( const char* prefix, uint idx, Sink& out, uint depth ) {
  char  name[1024];
  FILE* fj;
  RDef* D;
  uint  i,ok,below;
  qword have,orig_p,file_p;
  KidBuf kb;

  if( depth > JD_MAX_TDEPTH+1 ) { fprintf( stderr, "jpegdet: images nested past the limit\n" ); return 0; }
  if( idx >= n_rdef || !rdef[idx].used ) {
    fprintf( stderr, "jpegdet: the metainfo refers to image %08X, which it never defines\n", idx );
    return 0;
  }
  D = &rdef[idx];

  if( snprintf( name, sizeof(name), "%s%08X.jpg", prefix, idx )>=int(sizeof(name)) ) {
    fprintf( stderr, "jpegdet: prefix too long\n" ); return 0;
  }
  fj = fopen( name, "rb" );
  if( fj==0 ) {
    fprintf( stderr, "jpegdet: %s is missing -- cannot rebuild the stream without it\n", name );
    return 0;
  }
  // The file has to be exactly what "c" wrote: the image with its edits made,
  // plus whatever was appended to make it open.  Anything else means it was
  // changed or replaced, and splicing it in regardless would corrupt the output
  // without saying so.
  have = file_size_of( fj );
  if( have != D->file_len + D->add_len ) {
    fprintf( stderr, "jpegdet: %s is %llu bytes, the metainfo says %llu\n",
             name, (unsigned long long)have, (unsigned long long)(D->file_len + D->add_len) );
    fclose(fj); return 0;
  }
  rewind( fj );

  kb.init();
  ok = 1; below = 0;
  orig_p = 0;                       // how much of the original has been written
  file_p = 0;                       // how much of the file has been read
  for( i=0; ok && (i<D->n_edits); i++ ) {
    const REdit& E = D->ed[i];
    ok = 0;
    if( E.at-orig_p > D->file_len-file_p ) break;
    if( !copy_file( fj, E.at-orig_p, out ) ) break;
    file_p += E.at-orig_p; orig_p = E.at;
    if( E.drop > D->file_len-file_p ) break;
    file_p += E.drop;
    if( E.drop && (jd_seek( fj, file_p )!=0) ) break;

    if( E.kind==JDE_LIT ) {
      if( !out.put( E.lit, size_t(E.len) ) ) break;
    } else {
      ok = kb.put( prefix, E, out, depth+1 );
      if( ok!=1 ) { below = (ok==0); ok = 0; break; }
    }
    orig_p += E.len;
    ok = 1;
  }
  kb.done();

  if( ok ) {
    ok = copy_file( fj, D->file_len-file_p, out );
    orig_p += D->file_len-file_p;
  }

  fclose( fj );
  if( !ok ) {
    // A nested image that could not be rebuilt has already said why; saying
    // that its parent therefore does not fit adds nothing but noise.
    if( f_wrerr || below ) return 0;
    fprintf( stderr, "jpegdet: %s does not fit the metainfo's description of it\n", name );
    return 0;
  }
  if( orig_p != D->orig_len ) {
    fprintf( stderr, "jpegdet: rebuilding image %08X gave %llu bytes, the metainfo says %llu\n",
             idx, (unsigned long long)orig_p, (unsigned long long)D->orig_len );
    return 0;
  }
  return 1;
}

static int cmd_d( const char* prefix, const char* outname ) {
  char magic[9];
  FILE *f,*g;
  qword gap, orig_size, orig_hash, written;
  uint tag, version, idx, n;
  Fnv  H;
  Sink out;
  KidBuf kb;                    // for the pieces that are in no image
  REdit  E;

  if( is_ours( outname, prefix ) ) {
    fprintf( stderr, "jpegdet: %s is one of the files to be read; the output needs another name\n", outname );
    return 2;
  }
  {
    char name[1024];
    if( snprintf( name, sizeof(name), "%s.jdm", prefix )>=int(sizeof(name)) ) {
      fprintf( stderr, "jpegdet: prefix too long\n" ); return 2;
    }
    f = fopen( name, "rb" );
    if( f==0 ) { fprintf( stderr, "jpegdet: cannot read %s\n", name ); return 2; }
    if( fread( magic, 1, 8, f )!=8 || memcmp( magic, JDM_MAGIC, 8 )!=0 ) {
      fprintf( stderr, "jpegdet: %s is not a jpegdet metainfo file\n", name );
      fclose(f); return 2;
    }
  }
  f_bad = 0;
  version = get_u32( f );
  if( f_bad || (version<2) || (version>JDM_VERSION) ) {
    fprintf( stderr, "jpegdet: metainfo version %u, this build reads 2 to %u\n", version, JDM_VERSION );
    fclose(f); return 2;
  }

  g = fopen( outname, "wb" );
  if( g==0 ) { fprintf( stderr, "jpegdet: cannot write %s\n", outname ); fclose(f); return 2; }

  kb.init();
  out.g = g; out.h = &H; out.m = 0;
  H.init(); written = 0; n = 0; f_wrerr = 0;
  orig_size = 0; orig_hash = 0;

  while(1) {
    tag = uint( getc(f) );
    if( tag==uint(EOF) ) { fprintf( stderr, "jpegdet: metainfo ends without a terminator\n" ); goto fail; }

    if( tag==JDR_END ) {
      gap = get_u64( f );
      if( f_bad ) goto truncated;
      while( gap>0 ) {
        uint want = uint( (gap < qword(sizeof(copybuf))) ? gap : qword(sizeof(copybuf)) );
        uint got  = uint( fread( copybuf, 1, want, f ) );
        if( got==0 ) goto truncated;
        H.add( copybuf, got );
        if( fwrite( copybuf, 1, got, g )!=got ) goto wrfail;
        written += got; gap -= got;
      }
      orig_size = get_u64( f );
      orig_hash = get_u64( f );
      if( f_bad ) goto truncated;
      if( fread( magic, 1, 6, f )!=6 || memcmp( magic, JDM_END, 6 )!=0 ) {
        fprintf( stderr, "jpegdet: metainfo terminator is corrupt\n" ); goto fail;
      }
      break;
    }

    if( tag==JDR_CHILD ) {                      // a nested image, defined for later
      if( !read_def( f, version, &idx ) ) goto badrec;
      continue;
    }

    if( tag==JDR_IMAGE ) {                      // the gap before a top-level image
      gap = get_u64( f );
      if( f_bad ) goto truncated;
      while( gap>0 ) {
        uint want = uint( (gap < qword(sizeof(copybuf))) ? gap : qword(sizeof(copybuf)) );
        uint got  = uint( fread( copybuf, 1, want, f ) );
        if( got==0 ) goto truncated;
        H.add( copybuf, got );
        if( fwrite( copybuf, 1, got, g )!=got ) goto wrfail;
        written += got; gap -= got;
      }
      continue;
    }

    if( tag==JDR_IMAGE_DEF ) {                  // ... and the image itself
      if( !read_def( f, version, &idx ) ) goto badrec;
      if( !assemble( prefix, idx, out, 0 ) ) { if( f_wrerr ) goto wrfail; goto fail; }
      written += rdef[idx].orig_len;
      // Nothing refers to this image again, nor to those inside it.
      rdef_drop( rdef[idx] );
      n++;
      continue;
    }

    if( (tag==JDR_PIECE) && (version>=3) ) {    // part of an image outside of any
      memset( &E, 0, sizeof(E) );
      idx = read_what( f, E ) && (E.kind!=JDE_LIT) && child_ok( E );
      free( E.lit );
      if( !idx ) goto badrec;
      idx = kb.put( prefix, E, out, 1 );
      if( idx==2 ) goto badrec;
      if( idx==0 ) { if( f_wrerr ) goto wrfail; goto fail; }
      written += E.len;
      continue;
    }

    fprintf( stderr, "jpegdet: unknown record type '%c' in the metainfo\n",
             (tag>=0x20 && tag<0x7F) ? int(tag) : '?' );
    goto fail;
  }

  if( !close_ok( g ) ) goto wrfail_closed;
  fclose( f );
  rdef_free(); kb.done();

  if( written!=orig_size ) {
    fprintf( stderr, "jpegdet: rebuilt %llu bytes, the original was %llu\n",
             (unsigned long long)written, (unsigned long long)orig_size );
    return 1;
  }
  if( H.h!=orig_hash ) {
    fprintf( stderr, "jpegdet: the rebuilt stream does not match the original's hash\n" );
    return 1;
  }

  printf( "%u image(s), %llu bytes restored and verified\n", n, (unsigned long long)written );
  return 0;

badrec:
  fprintf( stderr, f_bad ? "jpegdet: the metainfo file is truncated\n"
                         : "jpegdet: a malformed image definition in the metainfo\n" );
  goto fail;
truncated:
  fprintf( stderr, "jpegdet: the metainfo file is truncated\n" );
  goto fail;
wrfail:
  fclose(g);
wrfail_closed:
  fprintf( stderr, "jpegdet: write error on %s\n", outname );
  fclose(f); rdef_free(); kb.done();
  remove( outname );
  return 2;
fail:
  fclose(g); fclose(f); rdef_free(); kb.done();
  // Whatever was written is a prefix of the original at best.  Leaving it named
  // as the restoration invites it being taken for one.
  remove( outname );
  return 2;
}

static void usage( const char* me ) {
  fprintf( stderr,
    "usage: %s [options] c <input> <prefix>    extract the JPEGs from a stream\n"
    "       %s d <prefix> <output>             put the stream back together\n"
    "\n"
    "\"c\" writes one <prefix>NNNNNNNN.jpg per image plus <prefix>.jdm, which holds\n"
    "everything else in the stream.  \"d\" needs only those and rebuilds the input\n"
    "byte for byte, verifying its size and hash.\n"
    "\n"
    "  -s    structure only: do not decode the entropy-coded scans.  Much faster.\n"
    "        Scan headers and Huffman tables are still checked, but nothing\n"
    "        verifies the data itself, so a candidate is likelier to be believed.\n"
    "  -r    relaxed: accept an image whose entropy data does not decode cleanly.\n"
    "        One nested in another image is accepted like that without it.\n"
    "  -t    also carve a final image that the stream cut short, appending the EOI\n"
    "        it needs to open (\"d\" removes it again).\n"
    "  -n    leave nested images where they are.  By default every JPEG found in an\n"
    "        image's APPn and COM segments -- Exif, JFXX, Photoshop, MakerNote,\n"
    "        FlashPix, JUMBF, XMP base64 -- is written out as an image of its own,\n"
    "        and the segment that carried it is patched, so what is left is still\n"
    "        a JPEG.\n"
    "  -A    anchor only on FF D8 FF.  Faster on a big stream, but misses an\n"
    "        image whose SOI is followed by something other than a marker.\n"
    "  -m N  ignore anything shorter than N bytes (default 128).\n"
    "  -L N  give up on a candidate that reads N bytes without a frame header\n"
    "        (default 16777216).\n"
    "  -v    list every image as it is found, and every candidate turned down.\n", me, me );
}

int main( int argc, char** argv ) {

  Opts O;
  int argi = 1;

  O.f_entropy = 1;
  O.f_relaxed = 0;
  O.f_tail    = 0;
  O.min_size  = 128;
  O.sof_limit = 0;             // 0 = leave JpegProbe's default in place
  O.siglen    = 2;
  O.f_nothumb = 0;

  while( (argi<argc) && (argv[argi][0]=='-') && argv[argi][1] ) {
    const char* o = argv[argi]+1;
    if( o[1]!=0 ) { usage( argv[0] ); return 2; }
    switch( o[0] ) {
    case 's': O.f_entropy = 0; argi++; continue;
    case 'r': O.f_relaxed = 1; argi++; continue;
    case 't': O.f_tail    = 1; argi++; continue;
    case 'n': O.f_nothumb = 1; argi++; continue;
    case 'v': f_verbose   = 1; argi++; continue;
    case 'A': O.siglen    = 3; argi++; continue;
    case 'm': if( argi+1<argc ) { O.min_size  = qword(strtoull(argv[argi+1],0,0)); argi+=2; continue; } break;
    case 'L': if( argi+1<argc ) { O.sof_limit = qword(strtoull(argv[argi+1],0,0)); argi+=2; continue; } break;
    }
    usage( argv[0] ); return 2;
  }

  if( argi+3 > argc ) { usage( argv[0] ); return 2; }

  if( (argv[argi][0]=='c') && (argv[argi][1]==0) )
    return cmd_c( argv[argi+1], argv[argi+2], O );

  if( (argv[argi][0]=='d') && (argv[argi][1]==0) )
    return cmd_d( argv[argi+1], argv[argi+2] );

  usage( argv[0] );
  return 2;
}
