// prelude: struct RemoveConst_, included by komla-jpeg.cpp inside namespace kj.

template <class T> struct RemoveConst_ {
  using type = T;
};
template <class T> struct RemoveConst_<const T> {
  using type = T;
};
