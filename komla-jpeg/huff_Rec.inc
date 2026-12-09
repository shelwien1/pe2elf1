// huff: struct Rec, included by komla-jpeg.cpp inside namespace kj.

/// The choices of the original scan fed so far (end-of-band entries before `eob_base` are used).
struct Rec {
  Vec<u8> pads;
  bool not_ones = false;
  Vec<bool> eob_end;
  u32 eob_base = 0;
};
