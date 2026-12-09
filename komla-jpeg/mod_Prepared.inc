// mod: struct Prepared, included by komla-jpeg.cpp inside namespace kj.

// Everything needed to code the stripes and write the file.
struct Prepared {
  // container bytes before the stripe table (the complete file in a stored mode)
  Vec<u8> header;
  // header blob (input for `m_encode_stripe`)
  Vec<u8> blob;
  // coefficients of each stripe
  Vec<Vec<i16> > stripes;
  JpegInfo info;
};
