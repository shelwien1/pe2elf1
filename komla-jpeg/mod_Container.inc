// mod: struct Container, included by komla-jpeg.cpp inside namespace kj.

// A parsed .komla JPEG container.
struct Container {
  u8 mode = 0;
  usize len = 0;
  u32 crc = 0;
  // stored modes: the payload; JPEG mode: unused
  Slice<u8> payload;
  Vec<u8> blob;
  // data after the end of the image: kind, coded bytes and length (decoded by `finish`)
  Tuple<u8, Slice<u8>, usize> trailer{TRAILER_CM, Slice<u8>{}, 0};
  Slice<u8> side;
  Vec<Slice<u8> > stripes;
};
