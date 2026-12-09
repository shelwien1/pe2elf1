// strong: struct SRate, included by komla-jpeg.cpp inside namespace kj.

/// The strong model's rates of adaptation (see `Cdf`, `adapt_bit`).
struct SRate {
  static constexpr u8 LIMIT = S_LIMIT;
  static constexpr u32 BIT_SHIFT = S_BIT_SHIFT;
  static KJ_INLINE u32 shift(u8 cnt) {
    return S_SHIFT[cnt];
  }
};
