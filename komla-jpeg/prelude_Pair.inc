// prelude: struct Pair, included by komla-jpeg.cpp inside namespace kj.

// Rust's tuples: Pair (with C++'s member names first and second) and Tuple<...> (_0, _1, ...);
// get<I>(t) is t.I.
template <class A, class B> struct Pair {
  A first;
  B second;

  constexpr Pair() : first(), second() {
  }

  constexpr Pair(const A& a, const B& b) : first(a), second(b) {
  }

  template <class X, class Y> constexpr Pair(X&& a, Y&& b) : first(forward<X>(a)), second(forward<Y>(b)) {
  }
};
