// prelude: struct Result, included by komla-jpeg.cpp inside namespace kj.

// Rust's Result<T, E> as data: `is_ok` says which of the two holds the value.
template <class T, class E> struct Result {
  bool is_ok = false;
  T ok{};
  E err{};
};
