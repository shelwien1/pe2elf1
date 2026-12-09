// format: struct Comp, included by komla-jpeg.cpp inside namespace kj.

struct Comp {
  u8 id = 0;
  usize h = 0;
  usize v = 0;
  usize tq = 0;
  /// blocks covering the component's samples
  usize bw = 0;
  usize bh = 0;
  /// blocks including the padding of interleaved MCUs
  usize pw = 0;
  usize ph = 0;
  /// quantization table (natural order) in effect at the component's first scan
  Arr<u16, 64> q{};
};
