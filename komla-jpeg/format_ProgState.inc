// format: struct ProgState, included by komla-jpeg.cpp inside namespace kj.

struct ProgState {
  u32 eobrun = 0;
  Vec<u8> be;
};
