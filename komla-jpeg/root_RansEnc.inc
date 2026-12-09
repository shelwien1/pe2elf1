// root: struct RansEnc, included by komla-jpeg.cpp inside namespace kj.

template <class L_, class R> struct RansEnc {
  using L = L_;
  static constexpr bool DEC = false;
  Vec<u32> ops;
  /// blocks in the current chunk
  u32 blocks = 0;
  Vec<u8> out;
  /// (Rust field `raw`, renamed: it clashes with the method `raw`)
  Vec<u8> raw_;
  u64 racc = 0;
  u32 rbits = 0;
  /// set when a value outside what the format can represent was coded (the output is unusable)
  bool bad = false;

  static RansEnc new_() {
    RansEnc e;
    e.ops.reserve(CHUNK+4096);
    return e;
  }

  #include "root_RansEnc_flush_chunk.inc"

  KJ_INLINE void push(u32 op) {
    ops.push_back(op);
  }

  /// Whether every coded value was representable (see `bad`).
  bool ok() const {
    return !bad;
  }

  /// Returns (rANS-coded bytes, raw bits).
  Pair<Vec<u8>, Vec<u8> > finish() {
    if( !ops.empty()||out.empty() ) {
      flush_chunk();
    }
    Vec<u8> o = move(out);
    out = Vec<u8>{};
    while( rbits>=8 ) {
      rbits -= 8;
      raw_.push_back((u8)(racc>>rbits));
    }
    if( rbits>0 ) {
      raw_.push_back((u8)(racc<<(8-rbits)));
    }
    return {move(o), move(raw_)};
  }

  // ---- the coder interface (see above)
  KJ_INLINE usize sym(Cdf<R>& c, u8& cnt, usize n, usize s) {
    // (a symbol out of range, such as the exponent of a DC residual of 16 or more bits from
    // damaged coefficients, cannot be decoded: the stripe is marked and coded with the last
    // symbol instead, and the caller stores the file as it is)
    bad |= s>=n;
    s = min<usize>(s, n-1);
    code(c, s);
    c.template update<L>(cnt, s, n);
    return s;
  }

  KJ_INLINE usize code(const Cdf<R>& c, usize s) {
    Pair<u32, u32> iv = c.interval(s);
    u32 start = iv.first, freq = iv.second;
    push(start|((freq-1)<<16));
    return s;
  }

  KJ_INLINE u32 bit(Bit& p, u32 b) {
    u32 q = (u32)p;
    push(select_unpredictable<u32>(b!=0, q|((PROB_ONE-q-1)<<16), (q-1)<<16));
    p = adapt_bit<R>(p, b);
    return b;
  }

  KJ_INLINE u32 raw(u32 v, u32 n) {
    bad |= !(1<=n&&n<=24)||(v>>n)!=0;
    n = clamp<u32>(n, 1, 24);
    racc = (racc<<n)|(u64)v;
    rbits += n;
    if( rbits>=32 ) {
      rbits -= 32;
      u32 x = (u32)(racc>>rbits);
      raw_.push_back((u8)(x>>24));
      raw_.push_back((u8)(x>>16));
      raw_.push_back((u8)(x>>8));
      raw_.push_back((u8)x);
    }
    return v;
  }

  KJ_INLINE void block() {
    if( ops.size()>=CHUNK ) {
      flush_chunk();
    }
    blocks += 1;
  }
};
