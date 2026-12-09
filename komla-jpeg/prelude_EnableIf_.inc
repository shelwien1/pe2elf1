// prelude: struct EnableIf_, included by komla-jpeg.cpp inside namespace kj.

template <bool B, class T = void> struct EnableIf_ {};
template <class T> struct EnableIf_<true, T> {
  using type = T;
};
