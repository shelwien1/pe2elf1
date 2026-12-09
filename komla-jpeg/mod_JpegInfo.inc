// mod: struct JpegInfo, included by komla-jpeg.cpp inside namespace kj.

// Summary of a JPEG for display.
struct JpegInfo {
  u32 width = 0;
  u32 height = 0;
  bool progressive = false;
  // e.g. "4:2:0", "4:4:4", "gray"
  String sampling;
  u32 stripes = 0;
  // how the file is stored: MODE_RAW, MODE_CM or MODE_JPEG
  u8 mode = 0;
  // why the file could not be recompressed (empty if it was)
  String note;
};
