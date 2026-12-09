// root: struct CountedBits, included by komla-jpeg.cpp inside namespace kj.

/// Binary probabilities that adapt more slowly the more often they have been updated (the common
/// part of FCountedBits and SCountedBits).
struct CountedBits {
  SliceMut<Bit> p;
  SliceMut<u8> cnt;
#ifdef KJ_TRAIN
  u64* st = nullptr;
  usize train_n() const {
    return 2;
  }

#endif

  /// Codes bit `b` with probability `i` (an index bounded by construction).
  template <class I> KJ_INLINE u32 bit(I& io, usize i, u32 b) {
    // every index is computed from components that are each masked or clamped to the
    // table's dimensions; `cnt` has the same length
    Bit& p_ = p[i];
    u8& k = cnt[i];
    // the coder's own update (at the fixed rate) goes to a copy
    Bit copy = p_;
    u32 r = io.bit(copy, b);
    KJ_ST(*this, i, r);
    adapt_counted(p_, k, r);
    return r;
  }
};
