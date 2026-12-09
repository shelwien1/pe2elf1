// huff: struct SeqState, included by komla-jpeg.cpp inside namespace kj.

/// Where the encoder of a sequential scan stands between two MCU rows: the complete bytes
/// written so far, the bits of the incomplete byte and the DC predictions. With it, the rows
/// that follow can be encoded without the ones before.
struct SeqState {
  u64 bytes = 0;
  u32 nbits = 0;
  u32 bits = 0;
  Arr<i32, 4> pred{};
};
