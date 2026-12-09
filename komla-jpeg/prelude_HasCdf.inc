// prelude: struct HasCdf, included by komla-jpeg.cpp inside namespace kj.

/// Whether table type T holds distributions (FTable, STable) rather than bits.
template <class T> struct HasCdf {
  template <class U> static constexpr bool test(decltype(&U::cdf)) {
    return true;
  }

  template <class U> static constexpr bool test(...) {
    return false;
  }

  static constexpr bool value = test<T>(nullptr);
};
