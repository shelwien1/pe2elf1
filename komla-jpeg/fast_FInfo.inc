// fast: struct FInfo, included by komla-jpeg.cpp inside namespace kj.

/// What a block's right and lower neighbours use: its nonzero counts.
struct FInfo {
  u8 nz77 = 0;
  u8 nzr = 0;
  u8 nzc = 0;
  /// token of the DC prediction error
  u8 dct = 0;
};
