// prelude: struct Arr, included by komla-jpeg.cpp inside namespace kj.

// Rust's [T; N]
template <class T, usize N> struct Arr {
  T el[N];

  constexpr T& operator[](usize i) {
    KJ_BOUND(i<N);
    return el[i];
  }

  constexpr const T& operator[](usize i) const {
    KJ_BOUND(i<N);
    return el[i];
  }

  constexpr T* data() {
    return el;
  }

  constexpr const T* data() const {
    return el;
  }

  static constexpr usize size() {
    return N;
  }

  constexpr T* begin() {
    return el;
  }

  constexpr T* end() {
    return el+N;
  }

  constexpr const T* begin() const {
    return el;
  }

  constexpr const T* end() const {
    return el+N;
  }

  constexpr void fill(const T& v) {
    for( usize i = 0; i<N; i++ ) el[i] = v;
  }

  constexpr bool operator==(const Arr& o) const {
    for( usize i = 0; i<N; i++ ) {
      if( !(el[i]==o.el[i]) ) return false;
    }
    return true;
  }
};
