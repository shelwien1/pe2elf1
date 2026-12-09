// mod: struct Stripe, included by komla-jpeg.cpp inside namespace kj.

// A stripe on its way through compression: its coefficients and the choices its scans made.
struct Stripe {
  usize k = 0;
  Vec<Vec<i16> > bufs;
  Vec<ScanSide> sides;
};
