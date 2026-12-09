// prelude: struct Lim, included by komla-jpeg.cpp inside namespace kj.

// The range of an integer type (Rust's T::MIN, T::MAX).
template <class T> struct Lim {
  static constexpr bool SIGNED = (T)-1<(T)0;
  static constexpr T max() {
    return SIGNED ? (T)((((T)1<<(sizeof(T)*8-2))-1)*2+1) : (T) ~(T)0;
  }

  static constexpr T min() {
    return SIGNED ? (T)(-max()-1) : (T)0;
  }
};
