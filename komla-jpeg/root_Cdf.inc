// root: struct Cdf, included by komla-jpeg.cpp inside namespace kj.

/// Adaptive distribution over up to 15 symbols: `c[j]` is the cumulative frequency of the
/// symbols before symbol j (out of 2^15), so symbol s covers `c[s]..c[s + 1]`; `c[0] = 0` and
/// `c[j] = 2^15` from the end of the last symbol on. Every symbol keeps a frequency of at least
/// 1. The number of updates is kept separately (see `FTable`, `STable`).
template <class R> struct alignas(32) Cdf {
  Arr<u16, 16> _0{};

  /// A distribution over `n` symbols with initial weights `w` (any scale).
  static Cdf new_(usize n, Slice<u32> w) {
    KJ_ASSERT((2<=n&&n<=15)&&w.size()==n);
    u64 total = 0;
    for( u32 x : w ) {
      total += (u64)x+1;
    }
    Arr<u16, 16> c;
    c.fill((u16)PROB_ONE);
    c[0] = 0;
    u64 room = (u64)(PROB_ONE-(u32)n);
    u64 acc = 0;
    for( usize j = 1; j<n; j++ ) {
      acc += (u64)w[j-1]+1;
      c[j] = (u16)((u16)(acc*room/total)+(u16)j);
    }
    return Cdf{c};
  }

  /// The symbol whose interval contains `slot` (< 2^15): one less than the number of
  /// cumulative frequencies at or below it, which form a prefix because they increase.
  template <class L> KJ_INLINE usize find(u32 slot) const {
    return L::find(_0, (u16)slot)-1;
  }

  KJ_INLINE Pair<u32, u32> interval(usize s) const {
    u32 start = (u32)_0[s&15];
    return {start, (u32)_0[(s+1)&15]-start};
  }

  /// Moves every cumulative frequency towards its target by 2^-shift of the distance (the
  /// strong lanes round it up); `cnt` counts the updates, which raise the shift.
  template <class L> KJ_INLINE void update(u8& cnt, usize s, usize n) {
    L::update(_0, s+1, TARGETS.lo[n&15], TARGETS.hi[n&15], R::shift(cnt));
    cnt = (u8)(cnt+(u8)(cnt<R::LIMIT));
  }
};
