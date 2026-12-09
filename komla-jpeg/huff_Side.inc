// huff: struct Side, included by komla-jpeg.cpp inside namespace kj.

/// What a scan's coefficients do not determine, as the fast container stores it.
struct Side {
  /// padding bits of every flush; empty if they were all ones (what libjpeg writes)
  Vec<u8> pads;
  /// bytes after the final flush, before the next marker
  Vec<u8> garbage;
  /// end-of-band events of a progressive AC scan (numbered over the scan) at which the
  /// encoder had a choice and decided against libjpeg's rule
  Vec<u32> eob_flips;
};
