
#include "jpeg_marker.inc"

// Markers pjpg has a parser for.  Everything else that carries a length is
// still recognised and skipped correctly -- see init_lentag() in pjpg1.inc,
// which derives "has a length field" from the T.81 rule rather than a list
// (the old len2[] table omitted 11 length-bearing markers, so their payloads
// were scanned as data and any FF xx inside became a fabricated marker).
byte parsedtags[] = {
  M_SOF0, M_SOF1, M_SOF2, M_SOF3, M_SOF5, M_SOF6, M_SOF7,
  M_SOF9, M_SOF10,M_SOF11,M_SOF13,M_SOF14,M_SOF15,
  M_DHP,  M_EXP,  M_DNL,  M_DAC,
  M_DHT,  M_DQT,  M_SOS,  M_DRI,  M_COM,
  M_APP0, M_APP1, M_APP2, M_APP3, M_APP4,
  M_APP5, M_APP6, M_APP7, M_APP8, M_APP9,
  M_APP10,M_APP11,M_APP12,M_APP13,M_APP14,
  M_APP15,
  M_SOF55,M_LSE,
0 };

// Fatal parse errors.  A parser records one and exits; pjpg1.inc then ends the
// coroutine with a PJPG_ERR yield instead of QUIT, and main() exits non-zero.
enum JPEG_ERR {
  E_OK = 0,
  E_TRUNCATED,   // input ended inside a segment
  E_BADLEN,      // segment length too small for the marker it claims to be
  E_BADSOF,      // bogus frame header
  E_BADSOS,      // bogus scan header
  E_BADDHT,      // bogus Huffman table definition
  E_BADDQT,      // bogus quantisation table definition
  E_BADDAC,      // bogus arithmetic conditioning
  E_BADEXIF,     // malformed Exif/TIFF structure
};

static const char* jpeg_err_name( uint e ) {
  switch( e ) {
  case E_OK:        return "ok";
  case E_TRUNCATED: return "truncated";
  case E_BADLEN:    return "bad segment length";
  case E_BADSOF:    return "bad frame header";
  case E_BADSOS:    return "bad scan header";
  case E_BADDHT:    return "bad Huffman table";
  case E_BADDQT:    return "bad quantisation table";
  case E_BADDAC:    return "bad arithmetic conditioning";
  case E_BADEXIF:   return "bad Exif structure";
  }
  return "unknown";
}

//---------------------------------------------------------

int jdiv_round_up( int a, int b ) { return (a+b-1) / b; }

int jround_up( int a, int b ) { a+=b-1; return a-(a % b); }

template <typename T> T jmax( T a, T b ) { return a>b ? a : b; }

template <typename T> T jmin( T a, T b ) { return a<b ? a : b; }

//---------------------------------------------------------

struct JQUANT_TBL {
  word quantval[64];
  int sent_table; 
  int f_undef;

  JQUANT_TBL( void ) : f_undef(1) {}
};

struct JHUFF_TBL {
  byte bits[17];
  byte huffval[256];
  int sent_table;
};

// Decoding tree for one Huffman table, in the packJPG shape: node 0 is the
// root, l[]/r[] hold the child node index, and a value >= 256 is a leaf
// carrying symbol (value-256).
struct JHUFF_TREE {
  word l[256];
  word r[256];
};

struct jpeg_component_info {

  int component_id;
  int component_index;
  int h_samp_factor;
  int v_samp_factor;
  int quant_tbl_no;

  int dc_tbl_no;
  int ac_tbl_no;

  uint width_in_blocks;      // blocks per row covering the image
  uint height_in_blocks;     // block rows covering the image
  uint blocks_total;         // width_in_blocks * height_in_blocks

  int MCU_width;
  int MCU_height;
  int MCU_blocks;
};

//#include "HUF/huffman.inc"

struct cinfo {

  uint image_width;
  uint image_height;
  uint dnl_hint;             // the height to take where a frame declares 0: what
                             // the DNL after its first scan says, which a parser
                             // going forward learns only once that scan is over.
                             // Set by the frontend, not cleared by a parse
  int num_components;

  int input_scan_number;

  JQUANT_TBL quant_tbl[4];

  JHUFF_TBL dc_huff_tbl_ptrs[4];
  JHUFF_TBL ac_huff_tbl_ptrs[4];

  int data_precision;

  jpeg_component_info comp_info[256];

  int progressive_mode;
  int arith_code;

  byte arith_dc_L[16];
  byte arith_dc_U[16];
  byte arith_ac_K[16];

  uint restart_interval;

  int saw_JFIF_marker;

  byte JFIF_major_version;
  byte JFIF_minor_version;
  byte density_unit;
  word X_density;
  word Y_density;
  int saw_Adobe_marker;
  byte Adobe_transform;

  int max_h_samp_factor;
  int max_v_samp_factor;

  int comps_in_scan;
  jpeg_component_info* cur_comp_info[4];
  uint cs_cmp[4];            // the same components, as indices into comp_info

  uint MCUs_per_row;
  uint MCU_rows_in_scan;

  int blocks_in_MCU;
  int MCU_membership[10];

  int Ss, Se, Ah, Al;

  int eoi_reached;

  int saw_SOI;
  int saw_SOF;
  int next_restart_num;

//  huff_entropy_decoder huf;
};

constexpr uint jpeg_natural_order[64+16] = {
  0,  1,  8, 16,  9,  2,  3, 10,
 17, 24, 32, 25, 18, 11,  4,  5,
 12, 19, 26, 33, 40, 48, 41, 34,
 27, 20, 13,  6,  7, 14, 21, 28,
 35, 42, 49, 56, 57, 50, 43, 36,
 29, 22, 15, 23, 30, 37, 44, 51,
 58, 59, 52, 45, 38, 31, 39, 46,
 53, 60, 61, 54, 47, 55, 62, 63,
 63, 63, 63, 63, 63, 63, 63, 63,
 63, 63, 63, 63, 63, 63, 63, 63
};

