// strong: struct SBits, included by komla-jpeg.cpp inside namespace kj.

/// Binary probabilities.
struct SBits {
  SliceMut<Bit> p;

  static SBits new_(usize len) {
    return SBits{model_vec<Bit>(len, BIT_INIT)};
  }

  /// Codes bit `b` with the mean of probability `i` and probability `j` of `t2`.
  template <class I>
  KJ_INLINE u32 bit2(SBits& t2, I& io, usize i, usize j, u32 b) {
    Bit& p_ = p[i];
    Bit& q = t2.p[j];
    Bit m = (Bit)(((u32)p_+(u32)q+1)>>1);
    u32 r = io.bit(m, b);
    p_ = adapt_bit<SRate>(p_, r);
    q = adapt_bit<SRate>(q, r);
    return r;
  }
};
