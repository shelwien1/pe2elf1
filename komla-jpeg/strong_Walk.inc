// strong: struct Walk, included by komla-jpeg.cpp inside namespace kj.

/// The weight (out of 2^15) of the second of two distributions in their mean (`SLanes::mix`) per
/// group of contexts, adapted from the coded symbols: a symbol coded with frequency p in the mean
/// and f, t in the two costs about (t - f) / p bits less per unit of weight, so each weight
/// follows that gradient (2^-shift of it, dividing by p rounded up to a power of two).
struct Walk {
  SliceMut<i32> w;

  static Walk new_(usize groups) {
    return Walk{model_vec<i32>(groups, 1<<14)};
  }

  /// The weight of group `g` (an index bounded by construction).
  KJ_INLINE u16 get(usize g) const {
    return (u16)w[g];
  }

  /// Adapts group `g` to symbol `s` coded with mean `m` from a `SLanes::mix` of distributions
  /// that differ by `d`.
  KJ_INLINE void learn(usize g, const SCdf& m, const Arr<u16, 16>& d, usize s, u32 shift) {
    // (from 1 to 2^15: every symbol has a frequency of at least 1)
    u32 p = m.interval(s).second;
    i32 dt = (i32)(i16)d[(s+1)&15]-(i32)(i16)d[s&15];
    i32& wg = w[g];
    // (`& 31`: Rust's shift-amount masking in release builds; the amount is 0..15 here)
    wg = clamp<i32>(wg+((dt<<((lz32(p)-16)&31))>>shift), 0, (1<<15)-1);
  }
};
