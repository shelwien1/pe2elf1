// coder: struct BitCoder, included by komla-jpeg.cpp inside namespace kj.

// The trait's default method, for `C` (Encoder or Decoder).
template <class C> struct BitCoder {
  u32 code_raw(u32 value, u32 nbits) {
    u32 v = 0;
    for( u32 i = nbits; i-->0; ) {
      v = (v<<1)|static_cast<C*>(this)->code((value>>i)&1, 32768);
    }
    return v;
  }
};
