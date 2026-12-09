// mod: struct SliceInput, included by komla-jpeg.cpp inside namespace kj.

// impl Input for &[u8]
struct SliceInput : Input {
  explicit SliceInput(Slice<u8> b_) {
    b = b_;
  }
};
