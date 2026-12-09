// prelude: struct ArrVec, included by komla-jpeg.cpp inside namespace kj.

// A vector of at most N elements, held inline (no heap).
template <class T, usize N> struct ArrVec {
  Arr<T, N> el{};
  usize n = 0;

  void push_back(const T& v) {
    KJ_ASSERT(n<N);
    el[n++] = v;
  }

  T* data() {
    return el.data();
  }

  usize size() const {
    return n;
  }

  bool empty() const {
    return n==0;
  }

  void clear() {
    n = 0;
  }

  T* begin() {
    return el.data();
  }

  T* end() {
    return el.data()+n;
  }

  const T* begin() const {
    return el.data();
  }

  const T* end() const {
    return el.data()+n;
  }

  T& operator[](usize i) {
    KJ_BOUND(i<n);
    return el[i];
  }

  const T& operator[](usize i) const {
    KJ_BOUND(i<n);
    return el[i];
  }
};
