// jpegdiff -- keeps JPEG files as what is different between them and another one
// that shows the same thing.
//
//   jpegdiff c [-j] [-n] [-p] [-v] file1.jpg file2.jpg ... file1to2.dif
//                                            makes the difference
//   jpegdiff d [-n] [-p] file1.jpg file1to2.dif file2restored.jpg ...
//                                            makes file2 of it again
//
// There can be more than one file2, all in one .dif.  Each is made of file1 or of
// one before it, whichever takes less.  That is why a bigger one should be before
// those that could be made of it.  "d" needs only file1, and makes all of them.
//
// file2 always comes back bit by bit, whatever the two files are.  How small the
// difference is depends on how well file1 says what is in file2:
//
//   the same file                                            5 bytes, or 2 in
//     (nothing is decoded for that)                          a .dif with others
//   the same coefficients, coded in some other way           15-70 bytes
//     (progressive, arithmetic, restarts, other tables)
//   jpegtran's rotations, mirrorings and crops               15-110
//   made of file1 by a program whose way of doing it is      15-600, mostly
//     known here: compressed again at another quality,       under 100
//     turned, cropped, scaled, black bars added
//   put upright, or turned by a few degrees, by a program    5-25% of file2
//   a lens corrected, or in some other way bent              10-35%
//   text, a logo or something else on it, or a part moved    as without that, and
//                                                            what is new
//   thumbnails and previews of cameras and editors           5-45%
//   another scan of the same page                            40-50%
//   its colours changed: converted by an ICC profile, to     3-15%
//     CMYK, from it or to another RGB, or edited
//   the same picture in colour, if file1 is grey             5-35%
//   nothing in common                                        75-90% of file2
//
// How it works:
//
//  1. Both files are decoded to coefficients (jpgio.inc).  What is left of file2
//     without them, its headers and how it was coded, is little, and coded with
//     what is typical and file1's headers at hand.
//  2. What was done to file1 to get file2 is found by trying (jpgfind.inc): how
//     it is turned, what part of it was taken, how it was scaled and by what
//     filter, which IDCT size, upsampling, colour conversion, rounding, DCT.
//     CMYK is CMYK or YCCK by its Adobe marker, and one can be made of the other,
//     RGB or grey of both, and both of RGB or grey, before they are scaled or after
//     it.  How much of that becomes black depends on the program.
//     Colours that were converted by a colour profile, or changed by hand, are none of
//     that.  What became of them is measured (jpgtint.inc): B's colour for each point of
//     a grid over A's, as coarse as is best, up to 33 each way (17 for CMYK), and in
//     between as colour engines do it.  The .dif has that table, 20 to 1300 bytes mostly.  The
//     profiles are not looked at, so it does not matter which they were or whether the
//     files have them.
//     If one is turned a bit against the other, as scans are, by how much (up to
//     about 7 degrees) is had by least squares from how pixels are off.
//     Only "c" does this.  What it finds goes to the .dif, "-v" shows it.
//     The same goes for what is not the same everywhere (jpgwarp.inc): paper that
//     was not flat, a lens, a hand that moved.  That takes a displacement for each
//     point of a grid, as coarse as is best, which is linear in between.
//     When none of the known ways gives file2 exactly, it is measured (jpgfit.inc)
//     where in file1 each column and row was taken from, and by what filter.  That
//     covers cameras that make a preview of what file1 was made of, by leaving out
//     pixels here and there, and sharpening, blurring, or scaling in two steps.
//  3. That is done to file1 (jpgpix.inc), after it is put upright, up to the DCT
//     with file2's quantisation, but without rounding the result.
//  4. The coefficients of file2 are coded, given those values as a prediction
//     (jpgcm.inc).  Each has a distribution around its prediction, whose width is
//     learned as it goes for each frequency and neighbourhood.  When the
//     prediction is exact nothing is left to code but that it is.  When it is
//     not, a regression corrects it by how it was wrong before ("fitted").
//     Where little of file2 can be told from file1 another model takes over
//     (jpgcm2.inc), in which the prediction is one of many hints; the others are
//     the blocks and components before: near any place the colours are about luma
//     times something, which is fitted as it goes.  It learns slower, and takes
//     about twice the time, so both are tried on some of file2; this one with the
//     best prediction of each kind, as what is best for the first need not be here.
//     Where something is in file2 that is not in file1 at all, there is another
//     of these without the prediction.  Which MCUs it codes is in the .dif ("own"),
//     and is found by what each takes with either.
//  5. If the file made of all that still differs from file2, as when that is
//     damaged or has something after its end, the changes are added.
//
// What is not a JPEG file, or a lossless one, is coded as bytes, with file1's
// bytes to copy from.
//
// "c" tries whether the .dif gives file2 before it writes it.  When it says nothing
// and returns 0 file2 can be deleted.
//
// A .dif has a CRC32 of file2, so "d" says so if file1 is not the one it was made
// with, or the .dif is damaged.  All that "d" depends on is done with integers,
// or in doubles one step at a time where a program is followed that does so:
// a .dif made by one build can be used by any other (all of them are for 64 bits).  There is no promise that
// another version of this program can read it, as every change to what is
// predicted changes the format.
//
// What takes the time is there twice (jpgcore.inc): with AVX2 and FMA (jpgsimd.inc),
// and without for a CPU that has none, or for "-p".  That is found out when it runs,
// so it needs no compiler option.  -DNO_AVX2 leaves the first out.  Both restore the
// same.  "c" may find something a few bytes different, as rounding is not the same
// in its search.
//
// Which contexts the models have and the numbers in them are in IDX/*.idx, from which
// MOD/ is made ("mk.sh mod") that this includes; these are found by IDX/tune.py.  See
// IDX/IDX-FORMAT.md.  They are part of the format too.
//
// With "-j" the .dif is JPEG files (baseline, Huffman codes, all quantisers 1, no
// wrapper), one for each file2: what its coefficients are more than predicted.  That
// is for a program that packs these better than their Huffman codes do; as it is, it
// is larger.  Such a program does not know the prediction.  If it is good, nearly all
// that is different are coefficients that were about halfway between two values, so
// they are sorted by how close they were (jpgcm.inc, differ()).  What an image of it
// shows is of no use then.  If next to nothing is different there is no image, only a
// marker segment.  "d" sees which kind a .dif is.
//
// A preview that was not made of file1 but of what file1 was made of too cannot be
// had exactly: what file1's quantisation lost has to be added.
//
// Not found: where something that was moved to another place came from.  Colours that
// were not changed the same way all over the picture.
//
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif

#include <math.h>
#include "common.inc"
#include "jstd.inc"

static void out_of_memory( void ) { fprintf( stderr, "jpegdiff: out of memory\n" ); exit(2); }

// A malloc'd array that grows.
template <typename T> struct Vec {
  T*     p;
  size_t n, cap;
  void init( void ) { p=0; n=0; cap=0; }
  void done( void ) { free(p); init(); }
  void grow( size_t c ) {
    if( c<cap*2 ) c = cap*2;
    if( c<64 ) c = 64;
    T* q = (T*)realloc( p, c*sizeof(T) );
    if( q==0 ) out_of_memory();
    p = q; cap = c;
  }
  T* add( const T& x ) { T y = x; if( n==cap ) grow( n+1 ); p[n] = y; return &p[n++]; }
};

#include "jpgio.inc"
#include "mapping.inc"

static uint opt_v = 0;                  // say what was found
static uint opt_n = 0;                  // write over nothing
static uint opt_p = 0;                  // no AVX2
static uint opt_j = 0;                  // the .dif is JPEG files

// What headers are like, as Jfile.H has them, to start with: CMYK by Pillow and ImageMagick,
// libjpeg's (sequential first, as most are, and progressive), ImageMagick's, ffmpeg's, two
// of cameras for thumbnails, and Photoshop's.  What is later is found first; where to begin
// is at libjpeg's.
static const byte head_usual[] = {
  255,216,255,238,0,14,65,100,111,98,101,0,100,0,0,0,0,0,255,219,1,32,5,255,192,0,20,8,0,
  200,0,150,4,67,17,0,77,17,0,89,17,0,75,17,0,255,196,1,32,255,196,1,48,255,218,0,14,4,67,
  0,77,0,89,0,75,0,0,63,0,255,217,255,216,255,224,0,16,74,70,73,70,0,1,1,0,0,0,0,0,0,0,
  255,238,0,14,65,100,111,98,101,0,100,0,0,0,0,2,255,219,1,32,10,255,219,1,65,0,255,192,0,
  20,8,0,200,0,150,4,1,34,0,2,17,1,3,17,1,4,34,0,255,196,1,96,255,196,1,112,255,196,1,97,
  255,196,1,113,255,218,0,14,4,1,0,2,17,3,17,4,0,0,63,0,255,217,255,216,255,224,0,16,74,
  70,73,70,0,1,1,0,0,1,0,1,0,0,255,219,1,32,241,255,219,1,65,0,255,192,0,17,8,1,224,2,128,
  3,1,34,0,2,17,1,3,17,1,255,196,1,32,255,196,1,48,255,196,1,65,255,196,1,81,255,218,0,12,
  3,1,0,2,17,3,17,0,63,0,255,217,255,216,255,224,0,16,74,70,73,70,0,1,1,1,1,44,1,44,0,0,
  255,219,1,32,15,255,219,1,65,0,255,194,0,17,8,1,105,2,128,3,1,17,0,2,17,1,3,17,1,255,
  196,1,96,255,196,1,97,255,218,0,12,3,1,0,2,16,3,16,0,0,1,255,196,1,112,255,218,0,8,1,1,
  0,1,5,2,255,196,1,113,255,218,0,8,1,3,1,1,63,1,255,196,1,113,255,218,0,8,1,2,1,1,63,1,
  255,196,1,112,255,218,0,8,1,1,0,6,63,2,255,196,1,112,255,218,0,8,1,1,0,1,63,33,255,218,
  0,12,3,1,0,2,0,3,0,0,0,16,255,196,1,113,255,218,0,8,1,3,1,1,63,16,255,196,1,113,255,218,
  0,8,1,2,1,1,63,16,255,196,1,112,255,218,0,8,1,1,0,1,63,16,255,217,255,224,0,16,74,70,73,
  70,0,1,1,1,0,72,0,72,0,0,255,219,1,32,0,255,219,1,65,0,255,192,0,17,8,1,224,2,128,3,1,
  17,0,2,17,1,3,17,1,255,196,1,96,255,196,1,112,255,196,1,97,255,196,1,113,255,218,0,12,3,
  1,0,2,17,3,17,0,63,0,255,217,255,254,0,16,76,97,118,99,54,48,46,51,49,46,49,48,50,0,255,
  219,2,0,9,9,9,9,9,9,12,11,11,12,16,14,15,14,16,22,18,20,20,18,22,30,24,24,27,24,24,30,
  39,32,31,34,34,31,32,39,42,39,42,46,42,39,42,49,52,58,58,52,49,65,73,79,73,65,90,102,
  102,90,130,139,130,184,184,253,1,9,9,9,9,9,9,12,11,11,12,17,14,16,14,17,23,19,20,20,19,
  23,31,25,25,28,25,25,31,41,33,32,35,35,32,33,41,43,40,44,48,44,40,43,52,54,61,61,54,52,
  68,77,83,77,68,96,109,109,96,139,149,139,198,198,255,255,192,0,17,8,0,120,0,160,3,1,33,
  0,2,17,1,3,17,1,255,196,4,32,65,48,81,255,218,0,12,3,1,0,2,17,3,17,0,63,0,255,217,255,
  219,2,0,9,6,6,8,6,5,9,8,7,8,10,9,9,11,13,22,15,13,12,12,13,28,19,21,16,22,33,29,35,34,
  33,28,32,31,36,41,52,44,36,39,49,39,30,31,45,61,45,49,54,55,58,58,58,34,42,63,68,62,56,
  66,51,55,57,54,1,9,9,9,12,10,12,20,12,12,20,15,10,10,10,15,26,26,10,10,26,26,79,26,26,
  26,26,26,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,79,
  79,79,79,79,79,79,79,79,79,79,79,255,192,0,17,8,0,120,0,160,3,1,33,0,2,17,1,3,17,1,255,
  196,4,32,48,65,81,255,218,0,12,3,1,0,2,17,3,17,0,63,0,255,217,255,224,0,16,74,70,73,70,
  0,1,2,0,0,72,0,72,0,0,255,237,0,12,65,100,111,98,101,95,67,77,0,1,255,238,0,14,65,100,
  111,98,101,0,100,128,0,0,0,1,255,219,2,0,12,8,8,8,9,8,12,9,9,12,17,11,10,11,17,21,15,12,
  12,15,21,24,19,19,21,19,19,24,17,12,12,12,12,12,12,17,12,12,12,12,12,12,12,12,12,12,12,
  12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,1,13,11,11,13,14,13,16,14,14,16,20,
  14,14,14,20,20,14,14,14,14,20,17,12,12,12,12,12,17,17,12,12,12,12,12,12,17,12,12,12,12,
  12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,12,255,192,0,17,8,
  0,86,0,160,3,1,34,0,2,17,1,3,17,1,255,221,0,4,0,10,255,196,255,221,0,4,0,10,255,196,4,0,
  0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0,3,0,1,2,4,5,6,7,8,9,10,11,1,0,1,5,1,1,1,1,1,1,0,0,0,0,0,
  0,0,1,0,2,3,4,5,6,7,8,9,10,11,16,0,1,4,1,3,2,4,2,5,7,6,8,5,3,12,51,1,0,2,17,3,4,33,18,
  49,5,65,81,97,19,34,113,129,50,6,20,145,161,177,66,35,36,21,82,193,98,51,52,114,130,209,
  67,7,37,146,83,240,225,241,99,115,53,22,162,178,131,38,68,147,84,100,69,194,163,116,54,
  23,210,85,226,101,242,179,132,195,211,117,227,243,70,39,148,164,133,180,149,196,212,228,
  244,165,181,197,213,229,245,86,102,118,134,150,166,182,198,214,230,246,55,71,87,103,119,
  135,151,167,183,199,215,231,247,17,0,2,2,1,2,4,4,3,4,5,6,7,7,6,5,53,1,0,2,17,3,33,49,18,
  4,65,81,97,113,34,19,
};

// Before that, the colour profile that is in most of the files that have one: Hewlett-Packard's
// for sRGB.  What is not here is its curve, for 0..1023, which can be calculated.
static const byte head_srgb[] = {
  255,226,12,88,73,67,67,95,80,82,79,70,73,76,69,0,1,1,0,0,12,72,76,105,110,111,2,16,0,0,
  109,110,116,114,82,71,66,32,88,89,90,32,7,206,0,2,0,9,0,6,0,49,0,0,97,99,115,112,77,83,
  70,84,0,0,0,0,73,69,67,32,115,82,71,66,0,0,0,0,0,0,0,0,0,0,0,0,0,0,246,214,0,1,0,0,0,0,
  211,45,72,80,32,32,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,17,99,112,114,116,0,0,1,80,0,0,0,51,100,101,115,99,0,0,1,132,
  0,0,0,108,119,116,112,116,0,0,1,240,0,0,0,20,98,107,112,116,0,0,2,4,0,0,0,20,114,88,89,
  90,0,0,2,24,0,0,0,20,103,88,89,90,0,0,2,44,0,0,0,20,98,88,89,90,0,0,2,64,0,0,0,20,100,
  109,110,100,0,0,2,84,0,0,0,112,100,109,100,100,0,0,2,196,0,0,0,136,118,117,101,100,0,0,
  3,76,0,0,0,134,118,105,101,119,0,0,3,212,0,0,0,36,108,117,109,105,0,0,3,248,0,0,0,20,
  109,101,97,115,0,0,4,12,0,0,0,36,116,101,99,104,0,0,4,48,0,0,0,12,114,84,82,67,0,0,4,60,
  0,0,8,12,103,84,82,67,0,0,4,60,0,0,8,12,98,84,82,67,0,0,4,60,0,0,8,12,116,101,120,116,0,
  0,0,0,67,111,112,121,114,105,103,104,116,32,40,99,41,32,49,57,57,56,32,72,101,119,108,
  101,116,116,45,80,97,99,107,97,114,100,32,67,111,109,112,97,110,121,0,0,100,101,115,99,
  0,0,0,0,0,0,0,18,115,82,71,66,32,73,69,67,54,49,57,54,54,45,50,46,49,0,0,0,0,0,0,0,0,0,
  0,0,18,115,82,71,66,32,73,69,67,54,49,57,54,54,45,50,46,49,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,88,89,90,32,0,0,
  0,0,0,0,243,81,0,1,0,0,0,1,22,204,88,89,90,32,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,88,89,90,
  32,0,0,0,0,0,0,111,162,0,0,56,245,0,0,3,144,88,89,90,32,0,0,0,0,0,0,98,153,0,0,183,133,
  0,0,24,218,88,89,90,32,0,0,0,0,0,0,36,160,0,0,15,132,0,0,182,207,100,101,115,99,0,0,0,0,
  0,0,0,22,73,69,67,32,104,116,116,112,58,47,47,119,119,119,46,105,101,99,46,99,104,0,0,0,
  0,0,0,0,0,0,0,0,22,73,69,67,32,104,116,116,112,58,47,47,119,119,119,46,105,101,99,46,99,
  104,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
  0,0,0,0,100,101,115,99,0,0,0,0,0,0,0,46,73,69,67,32,54,49,57,54,54,45,50,46,49,32,68,
  101,102,97,117,108,116,32,82,71,66,32,99,111,108,111,117,114,32,115,112,97,99,101,32,45,
  32,115,82,71,66,0,0,0,0,0,0,0,0,0,0,0,46,73,69,67,32,54,49,57,54,54,45,50,46,49,32,68,
  101,102,97,117,108,116,32,82,71,66,32,99,111,108,111,117,114,32,115,112,97,99,101,32,45,
  32,115,82,71,66,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,100,101,115,99,0,0,0,0,0,0,
  0,44,82,101,102,101,114,101,110,99,101,32,86,105,101,119,105,110,103,32,67,111,110,100,
  105,116,105,111,110,32,105,110,32,73,69,67,54,49,57,54,54,45,50,46,49,0,0,0,0,0,0,0,0,0,
  0,0,44,82,101,102,101,114,101,110,99,101,32,86,105,101,119,105,110,103,32,67,111,110,
  100,105,116,105,111,110,32,105,110,32,73,69,67,54,49,57,54,54,45,50,46,49,0,0,0,0,0,0,0,
  0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,118,105,101,119,0,0,0,0,0,19,164,254,0,20,95,46,0,
  16,207,20,0,3,237,204,0,4,19,11,0,3,92,158,0,0,0,1,88,89,90,32,0,0,0,0,0,76,9,86,0,80,0,
  0,0,87,31,231,109,101,97,115,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,143,
  0,0,0,2,115,105,103,32,0,0,0,0,67,82,84,32,99,117,114,118,0,0,0,0,0,0,4,0,
};
enum { SRGB_N = 1024, SRGB_SIZE = sizeof(head_srgb)+SRGB_N*2, HEAD_FIRST = SRGB_SIZE+173 };
static byte head_dict[SRGB_SIZE+sizeof(head_usual)];
static struct HeadDict {
  HeadDict( void ) {
    byte* p = head_dict; memcpy( p, head_srgb, sizeof(head_srgb) ); p += sizeof(head_srgb);
    for( uint i=0; i<SRGB_N; i++ ) {                         // (none of them is nearer to a half than 0.00007)
      const double x = i/double(SRGB_N-1); const uint y = uint( 65535*(x<=0.04045 ? x/12.92 : pow( (x+0.055)/1.055, 2.4 ))+0.5 );
      *p++ = byte(y>>8); *p++ = byte(y);
    }
    memcpy( p, head_usual, sizeof(head_usual) );
  }
} head_make;

//=============================================================================
// The difference file.
//=============================================================================

//  byte       MAGIC
//  4 bytes    CRC32 of file2
//  what it takes to make it
//
// or for more than one
//
//  byte       MAGIC_N
//  4 bytes    CRC32 of all of them, one after the other
//  number     how many there are.  These are 7 bits to a byte, the lowest first,
//             with the high bit set when there are more.
//  for each
//    number     what it is made of: 0 is file1, 1 the first in here and so on
//    number     how many bytes it takes to make it
//    these bytes
//
// What it takes to make one is in jpgcore.inc.  If that is nothing it is the same
// file as what it is made of.

// With -j it is JPEG files, one after the other, and nothing else: one for each
// file2.  All but the differences of the coefficients is in APP15 segments right
// after SOI; if one is not enough the next goes on.  They have
//
//  4 bytes    "JDIF"
//  byte       IN_...: where the coefficients are
//  4 bytes    CRC32 of file2
//  number     what it is made of, as above
//  what it takes to make it
//
// Then DQT and so on, or, if there is no image, EOI.

enum { MAGIC = 0xD1, MAGIC_N = 0xD2 };
enum {
  IN_ALL = 1,           // all is in the segments, coefficients too.  Also without -j
  IN_IMAGE,             // the difference is the image
  IN_SORTED,            // sorted by how likely it was
  IN_NONE,              // there is no difference, and no image
  IN_FILE,              // file2 itself follows, as it is; its size is in the segment
};

struct Crc {
  uint t[256];
  void init( void ) { uint i,j,c; for( i=0; i<256; i++ ) { for( c=i,j=0; j<8; j++ ) c = c&1 ? (c>>1)^0xEDB88320u : c>>1; t[i] = c; } }
  uint of( const byte* p, size_t n, uint c=0 ) const { size_t i; c = ~c; for( i=0; i<n; i++ ) c = (c>>8)^t[(c^p[i])&255]; return ~c; }
};
static Crc CRC;

// A file that others are made of, and what can be had from it: that only after need()
struct Source {
  const byte* b; size_t n;
  Jfile J; uint f_jpg,f_had;
  Bytes text;                           // all but its image data
  void init( const byte* _b, size_t _n ) { b=_b; n=_n; J.init(); text.init(); f_jpg = f_had = 0; }
  void need( void ) {
    if( f_had ) return;
    f_had = 1;
    f_jpg = n<=0x7FFFFFFF ? J.parse( b, uint(n) ) : 0;
    if( f_jpg ) { text.put( J.H.p, J.H.n ); text.put( b+J.end, n-J.end ); } else J.F.f_ok = 0;
  }
  void done( void ) { J.done(); text.done(); }
};

static uint rd32( const byte* p ) { return uint(p[0])|(uint(p[1])<<8)|(uint(p[2])<<16)|(uint(p[3])<<24); }

//=============================================================================
// The part that takes time, in two versions.
//=============================================================================

struct Code {
  void (*init)( void );
  uint (*jpeg)( Source& A, Jfile& J, const byte* b, size_t n, Bytes& o, Bytes* img );      // what makes b of A; it is parsed as J.  IN_..., 0 if it cannot be
  void (*bytes)( const Source& A, const byte* b, size_t n, Bytes& o );         // the same for what is no JPEG file.  Both make a byte at least
  uint (*restore)( Source& A, const byte* d, size_t n, uint in, const byte* img, size_t n_img, Bytes& o );      // b again; 0 if it cannot be
};

// NO_AVX2: without that one.  If the compiler is told that there is AVX2 anyway
// there is no need for the other.
#if !defined(NO_AVX2) && (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
  #define HAVE_AVX2 1
  #include <immintrin.h>
  #if defined(__clang__) && !defined(__AVX2INTRIN_H)         // (older ones leave them out with -fms-compatibility)
    #include <avxintrin.h>
    #include <avx2intrin.h>
    #include <bmiintrin.h>
    #include <bmi2intrin.h>
    #include <fmaintrin.h>
  #endif
#endif

#if !HAVE_AVX2 || !defined(__AVX2__) || !defined(__FMA__) || !defined(__BMI2__)
namespace plain {
  #define F_AVX2 0
  #include "jpgcore.inc"
  #undef F_AVX2
}
#endif

#if HAVE_AVX2
#ifdef __clang__
#pragma clang attribute push( __attribute__((target("avx2,fma,bmi,bmi2,lzcnt"))), apply_to=function )
#else
#pragma GCC push_options
#pragma GCC target("avx2,fma,bmi,bmi2,lzcnt")
#endif
namespace avx2 {
  #define F_AVX2 1
  #include "jpgcore.inc"
  #undef F_AVX2
}
#ifdef __clang__
#pragma clang attribute pop
#else
#pragma GCC pop_options
#endif

// Does this CPU have it, and the system save its registers?
static uint cpu_avx2( void ) {
  uint a,b,c,d; const uint need = (1u<<12)|(1u<<27)|(1u<<28);     // FMA, OSXSAVE, AVX
  #define CPUID(n) __asm__ volatile( "cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(n), "c"(0) )
  CPUID(0); if( a<7 ) return 0;
  CPUID(1); if( (c&need)!=need ) return 0;
  CPUID(7); if( (b&0x128)!=0x128 ) return 0;                 // BMI1, AVX2, BMI2
  CPUID(0x80000000u); if( a<0x80000001u ) return 0;
  CPUID(0x80000001u); if( (c&32)==0 ) return 0;              // LZCNT
  #undef CPUID
  __asm__ volatile( ".byte 0x0f,0x01,0xd0" : "=a"(a), "=d"(d) : "c"(0) );      // xgetbv
  return (a&6)==6;
}
#endif

static const Code* code;

static void choose_code( uint f_plain ) {
#if HAVE_AVX2
  #if !defined(__AVX2__) || !defined(__FMA__) || !defined(__BMI2__)
    code = f_plain || !cpu_avx2() ? &plain::code : &avx2::code;
  #else
    code = &avx2::code;
  #endif
#else
  code = &plain::code;
#endif
  code->init();
}

//=============================================================================

static byte* read_file( const char* name, size_t& n ) {
  FILE* f = fopen( name, "rb" ); byte *p,*q; size_t c=1<<16, k;
  if( f==0 ) { fprintf( stderr, "jpegdiff: cannot open %s\n", name ); exit(2); }
  p = (byte*)malloc(c); if( p==0 ) out_of_memory();
  for( n=0; (k=fread( p+n, 1, c-n, f ))>0; ) {
    n += k; if( n<c ) continue;
    c *= 2; q = (byte*)realloc( p, c ); if( q==0 ) out_of_memory(); p = q;
  }
  if( ferror(f) ) { fprintf( stderr, "jpegdiff: cannot read %s\n", name ); exit(2); }
  fclose(f);
  return p;
}

static uint same( const byte* a, size_t n, const byte* b, size_t m ) { return (n==m) && ((n==0) || (memcmp( a, b, n )==0)); }

static uint same_name( const char* a, const char* b ) {
#ifdef _WIN32
  for( ; *a && *b; a++,b++ ) if( (*a!=*b) && !(strchr( "/\\", *a ) && strchr( "/\\", *b )) && ((*a|32)!=(*b|32) || ((*a|32)<'a') || ((*a|32)>'z')) ) return 0;
  return *a==*b;
#else
  return strcmp( a, b )==0;
#endif
}

// With opt_n a file that is there may only have the same in it already.
static uint may_write( const char* name, const Bytes& o ) {
  FILE* f; byte* p; size_t n; uint r;
  if( (opt_n==0) || ((f=fopen( name, "rb" ))==0) ) return 1;
  fclose( f ); p = read_file( name, n );
  r = same( p, n, o.p, o.n ); free( p );
  if( r==0 ) fprintf( stderr, "jpegdiff: %s is there already, and has something else in it\n", name );
  return r;
}

static void write_file( const char* name, const Bytes& o ) {
  FILE* f = fopen( name, "wb" );
  if( f && ((o.n==0) || (fwrite( o.p, 1, o.n, f )==o.n)) && (fclose(f)==0) ) return;
  fprintf( stderr, "jpegdiff: cannot write %s\n", name );
  exit(2);
}

// Is a piece of b somewhere in a, as it is?
static uint f_inside( const byte* a, size_t n, const byte* b, size_t m ) {
  size_t i,at,k = m/2<32 ? m/2 : 32; uint j; const byte *p,*e;
  if( (k<8) || (n<k) ) return 0;
  for( j=1; j<4; j++ ) {
    at = (m-k)/4*j;
    for( p=a,e=a+n-k+1; (p<e) && ((p=(const byte*)memchr( p, b[at], size_t(e-p) ))!=0); p++ ) {
      for( i=1; (i<k) && (p[i]==b[at+i]); i++ );
      if( i==k ) return 1;
    }
  }
  return 0;
}

struct File { const char* name; byte* p; size_t n; uint first; };       // first: which one is the first with the same in it

static void put_num( Bytes& o, size_t v ) { for( ; v>127; v>>=7 ) o.put( uint(v&127)|128 ); o.put( uint(v) ); }
static uint get_num( const byte*& d, const byte* e, size_t& v ) {
  uint i;
  for( v=0,i=0; (d<e) && (i<35); i+=7 ) { v |= size_t(*d&127)<<i; if( *d++<128 ) return 1; }
  return 0;
}

// What it takes to make a file2
struct Item {
  uint in; Bytes o,img; const File* B;  // img: without its SOI
  void init( const File* _B ) { in = IN_ALL; B = _B; o.init(); img.init(); }
  void done( void ) { o.done(); img.done(); }
  size_t size( void ) const { return o.n+img.n+(in==IN_FILE ? B->n : 0); }
};

// To make B, parsed as J if f_jpg, of A.
static void make_of( Source& A, const File& B, Jfile& J, uint f_jpg, Item& I ) {
  Bytes q; uint r=0;
  I.init( &B );
  if( f_jpg ) {
    r = code->jpeg( A, J, B.p, B.n, I.o, opt_j ? &I.img : 0 );
    if( r ) I.in = r;
    if( I.img.n && (I.size()>=B.n) ) r = IN_FILE;
    if( r && (f_inside( A.b, A.n, B.p, B.n )==0) ) goto Done;
  }
  q.init(); code->bytes( A, B.p, B.n, q );
  if( (r ? I.size() : opt_j ? B.n/2 : ~size_t(0))>q.n ) {
    if( opt_v ) printf( "  as bytes\n" );
    I.done(); I.init( &B ); I.o = q; return;
  }
  q.done(); if( r==0 ) r = IN_FILE;
Done:
  if( r==IN_FILE ) { I.done(); I.init( &B ); I.in = IN_FILE; put_num( I.o, B.n ); if( opt_v ) printf( "  as it is\n" ); }
}

// The item as JPEG files
static void put_jpeg( const Item& I, size_t from, Bytes& o ) {
  enum { MOST = 65533 };
  Bytes t; uint i,c = CRC.of( I.B->p, I.B->n ); size_t j,l;
  t.init(); t.put( (const byte*)"JDIF", 4 ); t.put( I.in ); for( i=0; i<4; i++ ) t.put( c>>(i*8) );
  put_num( t, from ); t.put( I.o.p, I.o.n );
  o.put( 0xFF ); o.put( 0xD8 );
  for( j=0; j<t.n; j+=l ) {
    l = t.n-j<MOST ? t.n-j : size_t(MOST);
    o.put( 0xFF ); o.put( 0xEF ); o.put( uint(l+2)>>8 ); o.put( uint(l+2) ); o.put( t.p+j, l );
  }
  t.done();
  if( I.img.n ) o.put( I.img.p, I.img.n ); else { o.put( 0xFF ); o.put( 0xD9 ); }
  if( I.in==IN_FILE ) o.put( I.B->p, I.B->n );
}

// The file that is in these n bytes, of S
static uint again( Source& S, const byte* d, size_t n, uint in, const byte* img, size_t n_img, Bytes& o ) {
  if( n ) return code->restore( S, d, n, in, img, n_img, o );
  o.put( S.b, S.n );
  return 1;
}

static uint is_jpeg_dif( const byte* d, size_t n ) { return (n>=10) && (memcmp( d, "\xFF\xD8\xFF\xEF", 4 )==0) && (memcmp( d+6, "JDIF", 4 )==0); }

// Reads one from d on.  img is from its SOI on.
struct Got { uint in,crc; size_t from; Bytes t; const byte *o,*img,*next; size_t n,n_img; };
static uint get_jpeg( const byte* d, const byte* e, Got& G ) {
  const byte* p = d+2; const byte* q; size_t l; uint i,m;
  G.t.init();
  if( !is_jpeg_dif( d, size_t(e-d) ) ) return 0;
  for( ;; p+=l+2 ) {                                         // to the end of the segments, then of the image
    if( e-p<2 || (p[0]!=0xFF) ) return 0;
    m = p[1]; if( m==0xD9 ) break;
    if( (e-p<4) || ((l=size_t(p[2]*256+p[3]))<2) || (size_t(e-p)<l+2) ) return 0;
    if( m==0xEF ) G.t.put( p+4, l-2 );
    if( m==0xDA ) { for( p+=l+2; (e-p>1) && ((p[0]!=0xFF) || (p[1]==0) || ((p[1]&0xF8)==0xD0)); p++ ) {} l = size_t(0)-2; }
  }
  p += 2;
  if( G.t.n<9 ) return 0;
  q = G.t.p; G.in = q[4]; G.crc = rd32( q+5 ); q += 9;
  if( get_num( q, G.t.p+G.t.n, G.from )==0 ) return 0;
  G.o = q; G.n = size_t(G.t.p+G.t.n-q); G.img = d; G.n_img = size_t(p-d); G.next = p; i = G.in;
  if( i==IN_FILE ) {
    if( (get_num( q, G.t.p+G.t.n, l )==0) || (l>size_t(e-p)) ) return 0;
    G.img = p; G.n_img = l; G.next = p+l;
  }
  return (i>=IN_ALL) && (i<=IN_FILE);
}
// How many there are; 0 if it is damaged
static size_t count_jpegs( const byte* d, size_t m ) {
  const byte* e = d+m; size_t n; Got G; uint r;
  for( n=0; d<e; n++ ) { r = get_jpeg( d, e, G ); G.t.done(); if( r==0 ) return 0; d = G.next; }
  return n;
}
static uint restore_jpegs( Source& A, const byte* d, size_t m, Vec<Bytes>& R ) {
  const byte *e = d+m; Source S; Bytes o; Got G; uint ok=1;
  for( R.init(); ok && (d<e); d=G.next ) {
    ok = get_jpeg( d, e, G ) && (G.from<=R.n); if( ok==0 ) { G.t.done(); break; }
    o.init();
    if( G.in==IN_FILE ) o.put( G.img, G.n_img );
    else {
      if( G.from ) { S.init( R.p[G.from-1].p, R.p[G.from-1].n ); ok = again( S, G.o, G.n, G.in, G.img, G.n_img, o ); S.done(); }
      else ok = again( A, G.o, G.n, G.in, G.img, G.n_img, o );
    }
    G.t.done(); R.add( o );
    if( CRC.of( o.p, o.n )!=G.crc ) ok = 0;
  }
  return ok;
}

// The files that are in d, of f1.  0 if it is damaged or not of f1.
static uint restore( Source& A, const byte* d, size_t m, Vec<Bytes>& R ) {
  const byte *e = d+m; Source S; Bytes o; size_t i,n=1,from,size; uint c=0,ok=1,want; const uint f_many = d[0]==MAGIC_N;
  if( is_jpeg_dif( d, m ) ) return restore_jpegs( A, d, m, R );
  R.init();
  want = rd32( d+1 ); d += 5;
  if( f_many && (get_num( d, e, n )==0) ) return 0;
  for( i=0; ok && (i<n); i++ ) {
    from = 0; size = size_t(e-d); o.init();
    if( f_many && ((get_num( d, e, from )==0) || (get_num( d, e, size )==0) || (from>i) || (size>size_t(e-d))) ) return 0;
    if( from ) { S.init( R.p[from-1].p, R.p[from-1].n ); ok = again( S, d, size, IN_ALL, 0, 0, o ); S.done(); } else ok = again( A, d, size, IN_ALL, 0, 0, o );
    d += size;
    c = CRC.of( o.p, o.n, c );
    R.add( o );
  }
  return ok && (c==want) && (d==e);
}

// Other sources than file1 for number k: of the files before it that are not smaller
// the closest in size, and of several with the same size the first.  px is that, 0
// for what is no JPEG file, or the same as one before.
enum { OTHERS = 3 };                    // so many are tried
enum { ENOUGH = 64 };                   // unless it takes no more bytes than this
static uint others( const Vec<qword>& px, uint k, uint* at ) {
  uint i,j,n=0;
  for( i=0; i<k; i++ ) {
    if( (px.p[i]<px.p[k]) || (px.p[k]==0) ) continue;
    for( j=0; (j<n) && (px.p[at[j]]!=px.p[i]); j++ );
    if( j<n ) continue;
    if( n<OTHERS ) n++; else if( px.p[at[n-1]]<px.p[i] ) continue;
    for( j=n-1; (j>0) && (px.p[at[j-1]]>px.p[i]); j-- ) at[j] = at[j-1];
    at[j] = i;
  }
  return n;
}

// The same for files with the same coefficients
static uint coefs_of( const Frame& F ) {
  uint i,c=F.w*65537+F.h;
  for( i=0; i<F.nc; i++ ) c = CRC.of( (const byte*)F.c[i].p, size_t(F.c[i].bw)*F.c[i].bh*64*sizeof(short), c );
  return c;
}

static int cmd_c( File* F, uint n, const char* name ) {
  static Source A,S; static Jfile J; Bytes o; Item best,q; Vec<Bytes> R; Vec<Item> D; Vec<qword> px; Vec<uint> co,W; uint i,j,k,m,c,f_jpg,from,at[OTHERS],redo=~0u; size_t all=0;
  // With the name of the .dif left out it is a file2 that would be written to.
  FILE* f = fopen( name, "rb" );
  if( f ) { byte t[10]; i = uint( fread( t, 1, sizeof(t), f ) ); fclose(f); if( (i>1) && (t[0]==255) && (t[1]==216) && !is_jpeg_dif( t, i ) ) { fprintf( stderr, "jpegdiff: %s is a JPEG file, the .dif has to be the last name\n", name ); return 2; } }
  for( i=0; i<=n; i++ ) if( same_name( name, F[i].name ) ) { fprintf( stderr, "jpegdiff: %s is to be read, the .dif has to have another name\n", name ); return 2; }
  for( i=0; i<=n; i++ ) {
    F[i].p = read_file( F[i].name, F[i].n );
    if( F[i].n>(i ? 0x7FFFFFFFu : 0xFFFFFFF0u) ) { fprintf( stderr, "jpegdiff: %s is too large\n", F[i].name ); return 2; }
    for( j=0; (j<i) && !same( F[i].p, F[i].n, F[j].p, F[j].n ); j++ );
    F[i].first = j; if( j<i ) { free( F[i].p ); F[i].p = F[j].p; }
  }
  A.init( F[0].p, F[0].n );
  o.init(); px.init(); co.init(); D.init(); W.init();
  for( k=0; k<n; k++ ) {
    const File& B = F[k+1];
    if( B.first<=k ) {
      if( opt_v ) printf( "%s: %u bytes, the same as %s\n", B.name, uint(B.n), F[B.first].name );
      best.init( &B ); D.add( best ); W.add( B.first ); px.add( 0 ); co.add( 0 ); all += B.n;
      continue;
    }
    if( A.f_had==0 ) { A.need(); if( opt_v && A.f_jpg ) printf( "%s: %ux%u\n", F[0].name, A.J.F.w, A.J.F.h ); }
    J.init(); f_jpg = J.parse( B.p, uint(B.n) );
    px.add( f_jpg ? qword(J.F.w)*J.F.h : 0 ); co.add( f_jpg ? coefs_of( J.F ) : 0 );
    if( opt_v && f_jpg ) printf( "%s: %ux%u, %u bytes, %u of headers\n", B.name, J.F.w, J.F.h, uint(B.n), uint(J.H.n) );
    if( opt_v && !f_jpg ) printf( "%s: %u bytes\n", B.name, uint(B.n) );
    // The same as one before it, but for the headers?
    for( from=f_jpg ? k : 0; from && ((px.p[from-1]!=px.p[k]) || (co.p[from-1]!=co.p[k])); from-- );
    if( from ) {
      if( opt_v ) printf( " of %s:\n", F[from].name );
      S.init( F[from].p, F[from].n ); make_of( S, B, J, f_jpg, best ); S.done();
    } else {
      make_of( A, B, J, f_jpg, best );
      m = others( px, k, at );
      for( i=0; (i<m) && (best.size()>ENOUGH); i++ ) {
        const File& X = F[at[i]+1];
        if( opt_v ) printf( " %u bytes; of %s:\n", uint(best.size()), X.name );
        S.init( X.p, X.n ); make_of( S, B, J, f_jpg, q ); S.done();
        if( q.size()<best.size() ) { Item t=best; best=q; q=t; from = at[i]+1; }
        q.done();
      }
    }
    J.done();
    if( opt_v && (n>1) ) printf( " %u bytes, made of %s\n", uint(best.size()), F[from].name );
    D.add( best ); W.add( from ); all += B.n;
  }
  for( c=0,i=1; i<=n; i++ ) c = CRC.of( F[i].p, F[i].n, c );
  while(1) {
    o.n = 0;
    if( opt_j ) for( k=0; k<n; k++ ) put_jpeg( D.p[k], W.p[k], o );
    else {
      o.put( n==1 ? uint(MAGIC) : uint(MAGIC_N) );
      for( i=0; i<4; i++ ) o.put( c>>(i*8) );
      if( n>1 ) put_num( o, n );
      for( k=0; k<n; k++ ) { const Bytes& t = D.p[k].o; if( n>1 ) { put_num( o, W.p[k] ); put_num( o, t.n ); } o.put( t.p, t.n ); }
    }
    j = restore( A, o.p, o.n, R );
    for( k=0; (k<n) && (k<R.n) && same( R.p[k].p, R.p[k].n, F[k+1].p, F[k+1].n ); k++ );
    for( i=0; i<R.n; i++ ) R.p[i].done();
    R.done();
    if( j && (k==n) ) break;
    // This is not to happen; but as bytes it can be done
    if( (k==n) || (k==redo) ) { fprintf( stderr, "jpegdiff: internal error, %s is not written: it would not give the files again\n", name ); return 3; }
    if( opt_v ) printf( "%s: internal error, it is done as bytes\n", F[k+1].name );
    from = W.p[k]; redo = k; D.p[k].done(); D.p[k].init( &F[k+1] );
    if( from ) { S.init( F[from].p, F[from].n ); code->bytes( S, F[k+1].p, F[k+1].n, D.p[k].o ); S.done(); } else code->bytes( A, F[k+1].p, F[k+1].n, D.p[k].o );
  }
  if( may_write( name, o )==0 ) return 2;
  write_file( name, o );
  if( opt_v ) printf( "%s: %.0f -> %.0f bytes\n", name, double(all), double(o.n) );
  return 0;
}

static int cmd_d( const char* name1, const char* name, char** out, uint n ) {
  static Source A; byte *a,*d; size_t na,m,k=1; Vec<Bytes> R; uint i;
  a = read_file( name1, na ); d = read_file( name, m );
  if( is_jpeg_dif( d, m ) ) k = count_jpegs( d, m );
  else if( (m<5) || ((d[0]!=MAGIC) && (d[0]!=MAGIC_N)) ) { fprintf( stderr, "jpegdiff: %s is not a file made by jpegdiff\n", name ); return 1; }
  else if( d[0]==MAGIC_N ) { const byte* p = d+5; if( get_num( p, d+m, k )==0 ) k = 0; }
  if( k && (k!=n) ) { fprintf( stderr, "jpegdiff: %s has %.0f files, there %s %u name%s for them\n", name, double(k), n==1 ? "is" : "are", n, n==1 ? "" : "s" ); return 2; }
  A.init( a, na );
  if( (k==0) || !restore( A, d, m, R ) ) {
    fprintf( stderr, "jpegdiff: %s is damaged, or not made with %s\n", name, name1 );
    return 1;
  }
  for( i=0; i<n; i++ ) if( may_write( out[i], R.p[i] )==0 ) return 2;
  for( i=0; i<n; i++ ) write_file( out[i], R.p[i] );
  return 0;
}

static void usage( void ) {
  fprintf( stderr,
    "jpegdiff c [-j] [-n] [-p] [-v] file1.jpg file2.jpg ... file1to2.dif  makes the difference\n"
    "jpegdiff d [-n] [-p] file1.jpg file1to2.dif file2restored.jpg ...    makes file2 of it again\n"
    "\n"
    "There can be more than one file2 in a .dif, best with the biggest first.  \"d\"\n"
    "needs as many names, in the same order.\n"
    "\n"
    "-j  the .dif is JPEG files, one for each file2, with the difference as an image of\n"
    "    quality 100.  It is larger, but made for a JPEG recompressor to pack it\n"
    "-n  if a file to be written is there already leave it as it is, and return 2 if\n"
    "    there is something else in it\n"
    "-p  without AVX2, which is used if the CPU has it.  The .dif is of use either way\n"
    "-v  say how file2 is made of file1 (-v -v: and what else was tried)\n" );
}

int main( int argc, char** argv ) {
  int a; uint i,n=0,f_opt=1; char** f; File* F;
  if( (argc<2) || (strlen(argv[1])!=1) || ((argv[1][0]!='c') && (argv[1][0]!='d')) ) { usage(); return 2; }
  f = (char**)malloc( size_t(argc)*sizeof(char*) ); F = (File*)malloc( size_t(argc)*sizeof(File) );
  if( (f==0) || (F==0) ) out_of_memory();
  for( a=2; a<argc; a++ ) {
    if( f_opt && (argv[a][0]=='-') && argv[a][1] ) {
      if( strcmp( argv[a], "-v" )==0 ) opt_v++;
      else if( strcmp( argv[a], "-vv" )==0 ) opt_v = 2;
      else if( strcmp( argv[a], "-n" )==0 ) opt_n = 1;
      else if( strcmp( argv[a], "-p" )==0 ) opt_p = 1;
      else if( strcmp( argv[a], "-j" )==0 ) opt_j = 1;
      else if( strcmp( argv[a], "--" )==0 ) f_opt = 0;
      else { usage(); return 2; }
    } else f[n++] = argv[a];
  }
  if( n<3 ) { usage(); return 2; }
  choose_code( opt_p ); CRC.init();
  if( argv[1][0]=='d' ) return cmd_d( f[0], f[1], f+2, n-2 );
  for( i=0; i<n-1; i++ ) F[i].name = f[i];
  return cmd_c( F, n-2, f[n-1] );
}
