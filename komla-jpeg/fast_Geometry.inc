// fast: struct Geometry, included by komla-jpeg.cpp inside namespace kj.

/// Geometry of a stripe for `f_encode_stripe` and `f_decode_stripe`; `rows[c]`: block rows held
/// per component (see `f_code_stripe`).
struct Geometry {
  Slice<usize> rows, width, v;
  Slice<Extent> ext;
  Slice<Arr<u16, 64> > q;
  usize mcu_rows = 0;
};
