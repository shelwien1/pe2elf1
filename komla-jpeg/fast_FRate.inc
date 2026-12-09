// fast: struct FRate, included by komla-jpeg.cpp inside namespace kj.

/// The fast model's rates of adaptation (see `Cdf`, `adapt_bit`).
struct FRate {
  static constexpr u8 LIMIT = F_LIMIT;
  static constexpr u32 BIT_SHIFT = F_BIT_SHIFT;
  static KJ_INLINE u32 shift(u8 cnt) {
    return F_SHIFT[(usize)(cnt&127)];
  }
};
