// format: struct Scan, included by komla-jpeg.cpp inside namespace kj.

struct Scan {
  ArrVec<usize, 4> comps;
  Vec<Option<Huff> > dc;
  Vec<Option<Huff> > ac;
  usize ss = 0;
  usize se = 0;
  u32 ah = 0;
  u32 al = 0;
  /// restart interval in MCUs (0 = none)
  usize ri = 0;
  /// offset in the header blob just after this scan's SOS segment
  usize blob_pos = 0;
  /// byte range of the entropy-coded data in the parsed input (empty for a blob)
  Pair<usize, usize> seg{0, 0};

  bool interleaved() const {
    return comps.size()>1;
  }
};
