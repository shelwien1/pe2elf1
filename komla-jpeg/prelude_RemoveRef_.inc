// prelude: struct RemoveRef_, included by komla-jpeg.cpp inside namespace kj.

// ----- what <utility> and <type_traits> would give
template <class T> struct RemoveRef_ {
  using type = T;
};
template <class T> struct RemoveRef_<T&> {
  using type = T;
};
template <class T> struct RemoveRef_<T&&> {
  using type = T;
};
