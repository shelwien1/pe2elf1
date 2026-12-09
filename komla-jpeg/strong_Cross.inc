// strong: struct Cross, included by komla-jpeg.cpp inside namespace kj.

/// Signs predicted from the block of an earlier component at the same place (`r`): its sign at
/// the same position, times the sign of the agreement so far (this block's coded coefficients
/// counted twice, plus the neighbours' totals `nb`). `xc`: 0 if `r` is the luma reference (in
/// half quantization steps), 1 if chroma; then `r2` may hold the luma reference as well, with
/// its own agreement.
struct Cross {
  const Arr<i16, 64>* r = nullptr;
  usize xc = 0;
  /// magnitude of this component per unit of `r` and of `r2`, times 256 (see `s_code_stripe`)
  Arr<u32, 2> rho{};
  i32 cum = 0;
  i32 nb = 0;
  /// (Option<&[i16; 64]>: nullptr = None)
  const Arr<i16, 64>* r2 = nullptr;
  i32 cum2 = 0;
  i32 nb2 = 0;
  /// decaying sums of the agreement of the component's previous blocks with `r` and `r2`
  Arr<i32, 2> g{};
  /// sum of the magnitudes coded so far (see `SInfo::asum`)
  u32 own = 0;

  /// The inputs of the interior value prediction from the references at `pos` (see NLSW), in
  /// this component's steps by `rho`, dequantized by `q`; without a sign of their own (the
  /// image's sign of the relation is left to the adapted weights).
  KJ_INLINE Pair<i32, i32> inputs(usize pos, i32 q) const {
    auto one = [&](const Arr<i16, 64>& rr, u32 rh) -> i32 {
                 return (i32)clamp<i64>(((i64)rr[pos&63]*(i64)rh*(i64)q)>>8, -((i64)1<<26), (i64)1<<26);
               };
    i32 x = one(*r, rho[0]);
    if( r2!=nullptr ) {
      return {x, one(*r2, rho[1])};
    } else if( xc==0 ) {
      return {0, x};
    } else {
      return {x, 0};
    }
  }

  /// The sign context (< NXS) and the predicted sign (true: negative), if there is a
  /// prediction: from `r`, with whether `r2` agrees; else from `r2`.
  KJ_INLINE Option<Pair<usize, bool> > pred(usize pos) const {
    Option<Pair<usize, bool> > p1 = xpred(*r, cum, nb, g[0], pos, xc==0);
    Option<Pair<usize, bool> > p2 = r2!=nullptr ? xpred(*r2, cum2, nb2, g[1], pos, true) : None;
    if( p1&&xc==0 ) {
      return Pair<usize, bool>{p1->first, p1->second};
    }
    if( p1&&!p2 ) {
      return Pair<usize, bool>{36+p1->first*3, p1->second};
    }
    if( p1&&p2 ) {
      return Pair<usize, bool>{36+p1->first*3+1+(usize)(p1->second!=p2->second), p1->second};
    }
    if( !p1&&p2 ) {
      return Pair<usize, bool>{144+p2->first, p2->second};
    }
    return None;
  }

  /// The context (< NXR) of a sign predicted as `pneg` otherwise (see `xagree`): by `r`, else
  /// by `r2`; with whether `r2` agrees as well (if both predict).
  KJ_INLINE usize agree(usize pos, bool pneg) const {
    usize x = xagree(*r, cum, nb, g[0], pos, pneg);
    if( r2!=nullptr ) {
      usize x2 = xagree(*r2, cum2, nb2, g[1], pos, pneg);
      usize both = (usize)((x!=0)&(x2!=0))*(1+(usize)(x2>3));
      return select_unpredictable<usize>(x!=0, x, x2)+NXA*both;
    }
    return x;
  }

  KJ_INLINE void update(usize pos, i32 x) {
    own += min<u32>(uabs32(x), 4095);
    i32 sx = s_signum32(x);
    cum += s_signum32((i32)(*r)[pos&63])*sx;
    if( r2!=nullptr ) {
      cum2 += s_signum32((i32)(*r2)[pos&63])*sx;
    }
  }
};
