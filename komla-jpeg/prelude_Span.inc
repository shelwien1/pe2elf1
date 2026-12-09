// prelude: struct Span, included by komla-jpeg.cpp inside namespace kj.

// Rust's &[T] and &mut [T]: Slice<T> = Span<const T>, SliceMut<T> = Span<T>.
template <class T> struct Span {
  using M = RemoveConst<T>;
  T* p = nullptr;
  usize n = 0;

  constexpr Span() = default;
  constexpr Span(T* data, usize size) : p(data), n(size) {
  }

  /// a SliceMut as a Slice
  template <class U, class = EnableIf<IS_CONST<T> &&IS_SAME<const U, T> > >
  constexpr Span(const Span<U>& s) : p(s.data()), n(s.size()) {
  }

  /// the elements of a vector or an array (of a temporary one only for a Slice)
  constexpr Span(Vec<M>& v) : p(v.data()), n(v.size()) {
  }

  template <class U = T, class = EnableIf<IS_CONST<U> > > constexpr Span(const Vec<M>& v) : p(v.data()), n(v.size()) {
  }

  template <usize N> constexpr Span(Arr<M, N>& a) : p(a.data()), n(N) {
  }

  template <usize N, class U = T, class = EnableIf<IS_CONST<U> > > constexpr Span(const Arr<M, N>& a) : p(a.data()), n(N) {
  }

  template <usize N> constexpr Span(ArrVec<M, N>& a) : p(a.data()), n(a.size()) {
  }

  constexpr T* data() const {
    return p;
  }

  constexpr usize size() const {
    return n;
  }

  constexpr bool empty() const {
    return n==0;
  }

  constexpr T* begin() const {
    return p;
  }

  constexpr T* end() const {
    return p+n;
  }

  constexpr T& operator[](usize i) const {
    KJ_BOUND(i<n);
    return p[i];
  }

  /// s[off..]
  constexpr Span subspan(usize off) const {
    KJ_BOUND(off<=n);
    return Span(p+off, n-off);
  }

  /// s[off..off + cnt]
  constexpr Span subspan(usize off, usize cnt) const {
    KJ_BOUND(off<=n&&cnt<=n-off);
    return Span(p+off, cnt);
  }
};
