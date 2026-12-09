// mod: struct Rd, included by komla-jpeg.cpp inside namespace kj.

// Sequential reader over an `Input`.
struct Rd {
  const Input* inp;
  u64 pos;

  u8 byte() {
    Arr<u8, 1> b{0};
    inp->read_at(pos, b);
    pos += 1;
    return b[0];
  }

  u64 varint() {
    u64 v = 0;
    for( u32 shift = 0; shift<64; shift += 7 ) {
      u8 b = byte();
      v |= ((u64)(u8)(b&0x7F))<<shift;
      if( (b&0x80)==0 ) {
        return v;
      }
    }
    fail("corrupt .komla file");
  }

  Vec<u8> bytes(u64 n) {
    if( n>sat_sub<u64>(inp->size(), pos) ) {
      fail("truncated .komla file");
    }
    Vec<u8> v((usize)n, 0);
    inp->read_at(pos, v);
    pos += n;
    return v;
  }

  // Skips `n` bytes; returns the position they start at.
  u64 skip(u64 n) {
    u64 p = pos;
    if( n>sat_sub<u64>(inp->size(), p) ) {
      fail("truncated .komla file");
    }
    pos += n;
    return p;
  }
};
