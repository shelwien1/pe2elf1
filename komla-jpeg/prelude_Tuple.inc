// prelude: struct Tuple, included by komla-jpeg.cpp inside namespace kj.

template <class A, class B, class C> struct Tuple<A, B, C> {
  A _0;
  B _1;
  C _2;

  constexpr Tuple() : _0(), _1(), _2() {
  }

  constexpr Tuple(const A& a, const B& b, const C& c) : _0(a), _1(b), _2(c) {
  }

  template <class X, class Y, class Z>
  constexpr Tuple(X&& a, Y&& b, Z&& c) : _0(forward<X>(a)), _1(forward<Y>(b)), _2(forward<Z>(c)) {
  }

  bool operator==(const Tuple& o) const {
    return _0==o._0&&_1==o._1&&_2==o._2;
  }
};
template <class A, class B, class C, class D> struct Tuple<A, B, C, D> {
  A _0;
  B _1;
  C _2;
  D _3;

  constexpr Tuple() : _0(), _1(), _2(), _3() {
  }

  template <class X, class Y, class Z, class W>
  constexpr Tuple(X&& a, Y&& b, Z&& c, W&& d) : _0(forward<X>(a)), _1(forward<Y>(b)), _2(forward<Z>(c)), _3(forward<W>(d)) {
  }
};
template <class A, class B, class C, class D, class E> struct Tuple<A, B, C, D, E> {
  A _0;
  B _1;
  C _2;
  D _3;
  E _4;

  constexpr Tuple(const A& a, const B& b, const C& c, const D& d, const E& e) : _0(a), _1(b), _2(c), _3(d), _4(e) {
  }
};
template <class A, class B, class C, class D, class E, class F> struct Tuple<A, B, C, D, E, F> {
  A _0;
  B _1;
  C _2;
  D _3;
  E _4;
  F _5;

  constexpr Tuple(const A& a, const B& b, const C& c, const D& d, const E& e, const F& f)
    : _0(a), _1(b), _2(c), _3(d), _4(e), _5(f) {
  }
};
