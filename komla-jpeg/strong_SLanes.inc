// strong: struct SLanes, included by komla-jpeg.cpp inside namespace kj.

/// The vector operations on a distribution: `find` counts the cumulative frequencies at or
/// below a slot, `update` moves lanes from `j` on towards `hi` and the others towards `lo` by
/// 2^-shift of the distance rounded up (so they get there), `mean2` averages two distributions
/// over the same alphabet, rounding up (so every symbol keeps a frequency of at least 1). Every
/// implementation computes the same integers.
/// (trait SLanes: implemented by SBase and SAvx2 below as static member functions:
///   find(c, slot) -> usize; update(c, j, lo, hi, shift); mean2(a, b) -> [u16; 16];
///   mean3b(a, b, c): 1/4 of `a`, 5/8 of `b` and 1/8 of `c`: `mean2(b, mean2(a, mean2(b, c)))`;
///   mix(a, b, w): `a` + (`b` - `a`) w / 2^15 for w below 2^15, rounded (half up: every symbol
///     keeps a frequency of at least 1), and `b` - `a` (wrapping);
///   sums(x, y, w, rows): the default body is in this struct, which SBase derives from.)
struct SLanes {
  /// For each column u (`rows` false) the sums over the rows g of x[g][u] w[0][g][u] -
  /// y[g][u] w[2][g][u] and of x[g][u] w[1][g][u] - y[g][u] w[3][g][u], or the same for each
  /// row over the columns (`rows` true), wrapping (natural order).
  static KJ_INLINE Arr<Arr<i32, 8>, 2> sums(const Arr<i16, 64>& x, const Arr<i16, 64>& y, Arr<const Arr<i32, 64>*, 4> w, bool rows) {
    Arr<Arr<i32, 8>, 2> s{};
    for( usize k = 0; k<64; k++ ) {
      i32 a = (i32)x[k];
      i32 b = (i32)y[k];
      usize i = rows ? k/8 : k%8;
      s[0][i] = (i32)((u32)s[0][i]+(u32)a*(u32)(*w[0])[k]-(u32)b*(u32)(*w[2])[k]);
      s[1][i] = (i32)((u32)s[1][i]+(u32)a*(u32)(*w[1])[k]-(u32)b*(u32)(*w[3])[k]);
    }
    return s;
  }
};
