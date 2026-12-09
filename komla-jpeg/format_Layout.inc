// format: struct Layout, included by komla-jpeg.cpp inside namespace kj.

struct Layout {
  Frame frame;
  Vec<Scan> scans;
  /// the input without entropy-coded data, up to and including EOI
  Vec<u8> blob;
  /// offset of the first byte after EOI in the parsed input
  usize end = 0;
};
