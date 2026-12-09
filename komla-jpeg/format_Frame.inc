// format: struct Frame, included by komla-jpeg.cpp inside namespace kj.

struct Frame {
  bool progressive = false;
  usize width = 0;
  usize height = 0;
  ArrVec<Comp, 4> comps;
  usize mcux = 0;
  usize mcuy = 0;
};
