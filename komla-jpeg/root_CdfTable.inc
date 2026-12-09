// root: struct CdfTable, included by komla-jpeg.cpp inside namespace kj.

/// Distributions with their update counts (the common part of FTable and STable).
template <class R> struct CdfTable {
  SliceMut<Cdf<R> > cdf;
  SliceMut<u8> cnt;
  usize n = 0;
#ifdef KJ_TRAIN
  u64* st = nullptr;
  usize train_n() const {
    return n;
  }

#endif

  /// Codes symbol `s` of `n` with distribution `i` (an index bounded by construction).
  template <class I> KJ_INLINE usize sym(I& io, usize i, usize n, usize s) {
    // every index is computed from components that are each masked or clamped to the
    // table's dimensions; `cnt` has the same length
    Cdf<R>& c = cdf[i];
    u8& k = cnt[i];
    usize r = io.sym(c, k, n, s);
    KJ_ST(*this, i, r);
    return r;
  }
};
