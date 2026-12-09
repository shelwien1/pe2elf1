// format: struct BitReader, included by komla-jpeg.cpp inside namespace kj.

struct BitReader {
  Slice<u8> seg;
  usize pos = 0;
  u64 acc = 0;
  u32 nbits = 0;
  Arr<u8, 16> hist{};
  usize hn = 0;
  u32 fake = 0;

  static BitReader new_(Slice<u8> seg) {
    BitReader r;
    r.seg = seg;
    r.pos = 0;
    r.acc = 0;
    r.nbits = 0;
    r.hist.fill(0);
    r.hn = 0;
    r.fake = 0;
    return r;
  }

  inline void fill() {
    while( nbits<=56 ) {
      u8 byte;
      u8 l;
      if( pos<seg.size() ) {
        u8 v = seg[pos];
        if( v==0xFF ) {
          if( pos+1<seg.size()&&seg[pos+1]==0 ) {
            byte = 0xFF;
            l = 2;
          } else {
            byte = 0;
            l = 0;
          }
        } else {
          byte = v;
          l = 1;
        }
      } else {
        byte = 0;
        l = 0;
      }
      if( l==0 ) {
        fake += 1;
      }
      pos += (usize)l;
      hist[hn&15] = l;
      hn += 1;
      acc |= (u64)byte<<(56-nbits);
      nbits += 8;
    }
  }

  inline u32 bits(u32 n) {
    if( n==0 ) {
      return 0;
    }
    if( nbits<n ) {
      fill();
    }
    u32 v = (u32)(acc>>(64-n));
    acc <<= n;
    nbits -= n;
    return v;
  }

  inline u8 huff(const Huff& h) {
    if( nbits<16 ) {
      fill();
    }
    u32 p = (u32)(acc>>48);
    u16 e = h.look[(usize)(p>>(16-LOOK_BITS))];
    if( e!=0 ) {
      u32 l = (u32)(e>>8);
      acc <<= l;
      nbits -= l;
      return (u8)e;
    }
    for( u32 l = LOOK_BITS+1; l<=16; l++ ) {
      i32 code = (i32)(p>>(16-l));
      if( code<=h.maxcode[(usize)l] ) {
        acc <<= l;
        nbits -= l;
        i32 idx = h.valptr[(usize)l]+code-h.mincode[(usize)l];
        // h.syms.get(idx as usize): a negative idx sign-extends to a huge index (None)
        usize ui = (usize)idx;
        if( ui<h.syms.size() ) {
          return h.syms[ui];
        }
        fail("corrupt Huffman data");
      }
    }
    fail("corrupt Huffman data");
  }

  /// Reads the padding bits of the current byte and moves to the next whole byte.
  /// Fails if the data consumed so far ran past the end of the segment.
  Pair<u8, bool> align() {
    u32 n = nbits%8;
    u8 pad = (u8)bits(n);
    bool ones = (u32)pad==((u32)1<<n)-1;
    usize unread = (usize)(nbits/8);
    u32 fake_unread = 0;
    for( usize i = 0; i<unread; i++ ) {
      u8 l = hist[(hn-1-i)&15];
      if( l==0 ) {
        fake_unread += 1;
      }
      pos -= (usize)l;
    }
    if( fake_unread!=fake ) {
      fail("scan data ends early");
    }
    fake = 0;
    acc = 0;
    nbits = 0;
    hn = 0;
    return {pad, ones};
  }
};
