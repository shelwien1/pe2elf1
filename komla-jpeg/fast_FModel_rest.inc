// fast: FModel::rest, included in the body of struct FModel (fast_FModel.inc).

/// Codes a magnitude class and the raw bits of a value (`t` = its token, `v` the value);
/// `sign`: raw, or predicted (`Some((sign context, predicted negative, predicted magnitude,
/// mantissa context))`), in which case the top mantissa bit is also coded with a probability.
template <class I>
KJ_INLINE i32 rest(I& io, usize t, i32 v, usize esc_ctx, Option<Tuple<usize, bool, u32, usize> > sign) {
  u32 a = uabs32(v);
  u32 neg = (u32)(v<0);
  Pair<u32, u32> range = token_range(esc, io, t, a, esc_ctx);
  u32 base = range.first, low = range.second;
  u32 m;
  if( sign ) {
    auto [ctx, pneg, pm, mctx] = *sign;
    u32 flip = esign.bit(io, ctx, neg^(u32)pneg);
    u32 m_in;
    if( low>0 ) {
      // where the prediction falls in the class, if the sign agreed with it
      u32 half = (u32)1<<(low-1);
      usize rel;
      if( flip!=0 ) {
        rel = 0;
      } else if( pm<base ) {
        rel = 1;
      } else if( pm<base+half ) {
        rel = 2;
      } else if( pm<base+2*half ) {
        rel = 3;
      } else {
        rel = 4;
      }
      u32 d = a-base;            // wrapping_sub
      u32 top = emant.bit(io, (mctx*5+min<usize>((usize)low, 5)-1)*5+rel, (d>>(low-1))&1);
      u32 r = low>1 ? io.raw(d&(half-1), low-1) : 0;
      m_in = (top<<(low-1))|r;
    } else {
      m_in = 0;
    }
    neg = flip^(u32)pneg;
    m = base+m_in;
  } else {
    u32 r = io.raw((neg<<low)|((a-base)&(((u32)1<<low)-1)), low+1);
    neg = r>>low;
    m = base+(r&(((u32)1<<low)-1));
  }
  // (Rust: if neg != 0 { -(m as i32) } else { m as i32 })
  return select_unpredictable(neg!=0, -(i32)m, (i32)m);
}
