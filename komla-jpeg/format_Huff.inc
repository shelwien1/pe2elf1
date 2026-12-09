// format: struct Huff, included by komla-jpeg.cpp inside namespace kj.

// (`syms` and `look` on the heap as in Rust: a file may have very many scans, each with a copy
// of its tables)
struct Huff {
  Vec<u8> syms;
  Arr<u16, 256> code{};
  Arr<u8, 256> len{};
  Vec<u16> look;
  Arr<i32, 18> maxcode{};
  Arr<i32, 17> valptr{};
  Arr<i32, 17> mincode{};

  #include "format_Huff_new_.inc"
};
