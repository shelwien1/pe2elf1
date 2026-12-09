// root: struct RansDec, included by komla-jpeg.cpp inside namespace kj.

template <class L_, class R> struct RansDec {
  using L = L_;
  static constexpr bool DEC = true;
  u32 x0 = 0;
  u32 x1 = 0;
  /// blocks left in the current chunk
  u32 left = 0;
  Slice<u8> data;
  usize pos = 0;
  Slice<u8> rdata;
  usize rpos = 0;
  u64 racc = 0;
  u32 rbits = 0;

  static RansDec new_(Slice<u8> data, Slice<u8> raw) {
    RansDec d;
    d.data = data;
    d.rdata = raw;
    d.next_chunk();
    return d;
  }

  // (#[cold], not marked in C++: GCC then decodes up to 1.6x slower; Clang is unaffected)
  void next_chunk() {
    // (Rust evaluates `(self.word() << 16) | self.word()` left to right)
    u32 h = word();
    u32 l = word();
    left = (h<<16)|l;
    h = word();
    l = word();
    x0 = (h<<16)|l;
    h = word();
    l = word();
    x1 = (h<<16)|l;
  }

  KJ_INLINE u32 peek() const {
    if( pos+2<=data.size() ) {
      return ((u32)data[pos]<<8)|(u32)data[pos+1];
    }
    return 0;
  }

  KJ_INLINE u32 word() {
    u32 w = peek();
    pos += 2;
    return w;
  }

  /// Renormalizes a state without a branch: below RANS_L it takes the next word.
  KJ_INLINE u32 renorm(u32 x) {
    u32 r = (u32)(x<RANS_L);
    u32 w = select_unpredictable<u32>(r!=0, peek(), 0);
    pos += 2*(usize)r;
    return (x<<(r<<4))|w;
  }

  /// True if the decoder read well past the end of either stream, which valid data never does.
  bool overrun() const {
    return pos>data.size()+8||rpos>rdata.size()+8;
  }

  // ---- the coder interface (see above)
  KJ_INLINE usize sym(Cdf<R>& c, u8& cnt, usize n, usize s) {
    s = code(c, s);
    c.template update<L>(cnt, s, n);
    return s;
  }

  KJ_INLINE usize code(const Cdf<R>& c, usize) {
    u32 x = x0;
    u32 slot = x&(PROB_ONE-1);
    usize s = c.template find<L>(slot);
    Pair<u32, u32> iv = c.interval(s);
    u32 start = iv.first, freq = iv.second;
    u32 xn = renorm(freq*(x>>PROB_BITS)+slot-start);
    x0 = x1;
    x1 = xn;
    return s;
  }

  KJ_INLINE u32 bit(Bit& p, u32) {
    u32 x = x0;
    u32 slot = x&(PROB_ONE-1);
    u32 q = (u32)p;
    u32 b = (u32)(slot>=q);
    Pair<u32, u32> sf = select_unpredictable<Pair<u32, u32> >(b!=0, {q, PROB_ONE-q}, {0, q});
    u32 start = sf.first, freq = sf.second;
    u32 xn = renorm(freq*(x>>PROB_BITS)+slot-start);
    x0 = x1;
    x1 = xn;
    p = adapt_bit<R>(p, b);
    return b;
  }

  KJ_INLINE u32 raw(u32, u32 n) {
    if( rbits<n ) {
      u32 w;
      if( rpos+4<=rdata.size() ) {
        w = ((u32)rdata[rpos]<<24)|((u32)rdata[rpos+1]<<16)|((u32)rdata[rpos+2]<<8)|(u32)rdata[rpos+3];
      } else {
        Arr<u8, 4> b{};
        for( usize i = 0; i<4; i++ ) {
          b[i] = rpos+i<rdata.size() ? rdata[rpos+i] : (u8)0;
        }
        w = ((u32)b[0]<<24)|((u32)b[1]<<16)|((u32)b[2]<<8)|(u32)b[3];
      }
      rpos += 4;
      racc |= (u64)w<<(32-rbits);
      rbits += 32;
    }
    u32 v = (u32)(racc>>(64-n));
    racc <<= n;
    rbits -= n;
    return v;
  }

  KJ_INLINE void block() {
    if( left==0 ) {
      next_chunk();
    }
    left = left-1;
  }
};
