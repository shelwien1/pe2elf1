// format: struct BitWriter, included by komla-jpeg.cpp inside namespace kj.

struct BitWriter {
  Vec<u8> out;
  u64 acc = 0;
  u32 nbits = 0;

  static BitWriter new_(usize cap) {
    BitWriter w;
    w.out.reserve(cap);
    w.acc = 0;
    w.nbits = 0;
    return w;
  }

  inline void put(u32 v, u32 n) {
    if( n==0 ) {
      return;
    }
    acc = (acc<<n)|((u64)v&(((u64)1<<n)-1));
    nbits += n;
    while( nbits>=8 ) {
      u8 b = (u8)(acc>>(nbits-8));
      out.push_back(b);
      if( b==0xFF ) {
        out.push_back(0);
      }
      nbits -= 8;
    }
  }

  inline void sym(const Huff& h, usize s) {
    // Rust's bounds check on h.len[s]: s can reach 256 for a coefficient of -32768
    // (bitlen 16) after a zero run of 15 (only on coefficients decoded from damaged input).
    if( s>=256 ) {
      panic("index out of bounds: the len is 256");
    }
    u8 l = h.len[s];
    if( l==0 ) {
      fail("symbol missing from Huffman table");
    }
    put((u32)h.code[s], (u32)l);
  }

  u32 pad_len() const {
    return (8-nbits%8)%8;
  }
};
