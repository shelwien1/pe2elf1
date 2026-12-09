// fast: struct Extent, included by komla-jpeg.cpp inside namespace kj.

/// Which blocks of a component a stripe codes.
struct Extent {
  /// DC and AC coded at all
  bool dc = false, ac = false;
  /// coded blocks: columns, and rows relative to the stripe's first row
  usize dc_w = 0, dc_h = 0, ac_w = 0, ac_h = 0;
};
