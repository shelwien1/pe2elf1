// huff: struct Codes, included by komla-jpeg.cpp inside namespace kj.

/// Huffman codes for encoding: code << 8 | length (0 if the symbol has no code).
struct Codes {
  Arr<u32, 256> _0;

  static Codes new_(const Huff& h) {
    Arr<u32, 256> t{};
    for( usize s = 0; s<256; s++ ) {
      t[s] = ((u32)h.code[s]<<8)|(u32)h.len[s];
    }
    return Codes{t};
  }
};
