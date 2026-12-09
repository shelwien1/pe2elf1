// prelude: struct NoneT, included by komla-jpeg.cpp inside namespace kj.

// Rust's Option<T>
struct NoneT {
  explicit constexpr NoneT(int) {
  }
};
