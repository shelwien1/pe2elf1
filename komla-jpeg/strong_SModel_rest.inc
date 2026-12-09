// strong: SModel::rest, included in the body of struct SModel (strong_SModel.inc).

/// Codes a magnitude class and the raw bits of a value (`t` = its token, `v` the value);
/// `sign`: raw, or predicted (`Some((sign context, predicted negative, predicted magnitude in
/// 1/16 steps, mantissa context, recent error level of the prediction, second mantissa
/// context))`), in which case the top two mantissa bits are also coded with a probability
/// (with the mean of two if there is a second context); without that, `xs`: the sign
/// predicted from another component (`Some((context, predicted negative))`).
template <class I>
KJ_INLINE i32 rest(I& io, usize t, i32 v, usize esc_ctx, Option<SRestSign> sign, Option<Pair<usize, bool> > xs) {
  u32 a = uabs32(v);
  u32 neg = (u32)(v<0);
  Pair<u32, u32> range = token_range(esc, io, t, a, esc_ctx);
  u32 base = range.first, low = range.second;
  u32 m;
  if( sign ) {
    usize ctx = get<0>(*sign);
    bool pneg = get<1>(*sign);
    u32 pm = get<2>(*sign);
    usize mctx = get<3>(*sign);
    usize eb = get<4>(*sign);
    Option<Pair<usize, i32> > second = get<5>(*sign);
    u32 flip = esign.bit(io, ctx, neg^(u32)pneg);
    u32 mm;
    if( low>0 ) {
      // where the prediction (1/16 steps) falls in the class and then in the
      // chosen half, by halves of the halves (2^sh steps each), if the sign agreed
      // with it
      auto at = [](u32 m_, u32 lo, u32 sh) -> usize {
                  return (usize)max<i32>(2+min<i32>(((i32)m_-(i32)(lo<<4))>>(sh+3), 4), 1);
                };
      auto rel = [&](u32 lo, u32 sh) -> usize {
                   return at(pm, lo, sh)*(usize)(flip^1);
                 };
      // (and so the continued block's coefficient, if it has the value's sign)
      auto nrel = [&](i32 nn, u32 lo, u32 sh) -> usize {
                    if( nn!=0&&(nn<0)==((flip^(u32)pneg)!=0) ) {
                      return at(uabs32(nn)<<4, lo, sh);
                    }
                    return 0;
                  };
      u32 half = (u32)1<<(low-1);
      u32 d = a-base;
      usize lc = min<usize>((usize)low, 5)-1;
      usize lb = ((mctx*5+lc)*4+eb)*7;
      auto l2 = [&](Pair<usize, i32> x, u32 lo, u32 sh) -> usize {
                  usize mctx2 = x.first;
                  i32 nn = x.second;
                  return ((mctx2*7+nrel(nn, lo, sh))*5+lc)*7;
                };
      usize r1 = rel(base, low-1);
      u32 top;
      if( second ) {
        top = emant.bit2(emant2, io, lb+r1, l2(*second, base, low-1)+r1, 2, (d>>(low-1))&1);
      } else {
        top = emant.bit(io, lb+r1, (d>>(low-1))&1);
      }
      if( low>1 ) {
        usize r2 = rel(base+(top<<(low-1)), low-2);
        u32 sec;
        if( second ) {
          sec = emant.bit2(emant2, io, EMANT2+lb+r2, EMANT2_2+l2(*second, base+(top<<(low-1)), low-2)+r2, 2,
                           (d>>(low-2))&1);
        } else {
          sec = emant.bit(io, EMANT2+lb+r2, (d>>(low-2))&1);
        }
        // (the lower bits of edge coefficients the same way, each by its position
        // below the top)
        u32 r = 0;
        if( low>2&&mctx<4 ) {
          u32 lo = base+(top<<(low-1))+(sec<<(low-2));
          for( u32 k = low-2; k-->0; ) {
            u32 b = emant.bit(io, EMANT3+((mctx*4+(usize)min<u32>(low-3-k, 3))*4+eb)*7+rel(lo, k), (d>>k)&1);
            r |= b<<k;
            lo += b<<k;
          }
        } else if( low>2 ) {
          r = io.raw(d&((half>>1)-1), low-2);
        }
        mm = (top<<(low-1))|(sec<<(low-2))|r;
      } else {
        mm = top<<(low-1);
      }
    } else {
      mm = 0;
    }
    neg = flip^(u32)pneg;
    m = base+mm;
  } else if( xs ) {
    usize ctx = xs->first;
    bool pneg = xs->second;
    u32 flip = csign.bit(io, ctx*3+min<usize>(t, 3)-1, neg^(u32)pneg);
    u32 r = low>0 ? io.raw((a-base)&(((u32)1<<low)-1), low) : 0;
    neg = flip^(u32)pneg;
    m = base+r;
  } else {
    u32 r = io.raw((neg<<low)|((a-base)&(((u32)1<<low)-1)), low+1);
    neg = r>>low;
    m = base+(r&(((u32)1<<low)-1));
  }
  i32 s = -(i32)neg;
  return ((i32)m^s)-s;
}
