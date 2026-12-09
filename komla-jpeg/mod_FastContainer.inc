// mod: struct FastContainer, included by komla-jpeg.cpp inside namespace kj.

// The parts of a fast-mode container, with positions in the input.
struct FastContainer {
  Vec<u8> blob;
  // kind, position and coded length in the input, restored length
  Tuple<u8, u64, u64, u64> trailer;
  Vec<u8> side;
  // position, rANS length and raw length of every stripe
  Vec<Tuple<u64, u64, u64> > stripes;
};
