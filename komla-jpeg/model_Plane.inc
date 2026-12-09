// model: struct Plane, included by komla-jpeg.cpp inside namespace kj.

struct Plane {
  /// blocks per row (padded) and rows in this stripe
  usize w = 0;
  usize h = 0;
  Arr<i32, 64> q{};
  bool luma = false;
  /// subsampling relative to the first component (luma): luma blocks per block, x and y
  usize sx = 0;
  usize sy = 0;
  Vec<u8> nz77;
  Vec<u8> nze;
  /// border pixels (x8, level shifted): row 7, row 6, column 7, column 6
  Vec<Arr<i16, 32> > border;
  Vec<i16> dcres;
  /// error of the blended prediction of each edge coefficient, in quantization steps
  Vec<Arr<u8, 14> > eerr;
  /// nonzero coefficients by zigzag position
  Vec<u64> mask;
  /// sum of absolute AC values
  Vec<u16> act;
  /// reconstructed pixels (x8, level shifted), kept for the first component only
  Vec<Arr<i16, 64> > pix;
  /// chroma: per block sums for the scale from luma (and from the first chroma component)
  Vec<Arr<i64, 4> > cfl;
  bool dc_coded = false;
  bool ac_coded = false;
  usize dc_w = 0;
  usize dc_h = 0;
  usize ac_w = 0;
  usize ac_h = 0;
};
