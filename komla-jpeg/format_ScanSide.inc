// format: struct ScanSide, included by komla-jpeg.cpp inside namespace kj.

/// Choices recorded while decoding one scan.
struct ScanSide {
  /// padding bits written at each flush (restart interval end and scan end)
  Vec<u8> pads;
  /// bytes after the final flush, before the next marker
  Vec<u8> garbage;
  /// for every end-of-band event of a progressive AC scan: did the run end there?
  Vec<bool> eob_end;
  /// some padding bits were not all ones
  bool pads_not_ones = false;
};
