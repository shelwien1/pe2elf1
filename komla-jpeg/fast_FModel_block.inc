// fast: FModel::block, included in the body of struct FModel (fast_FModel.inc).

/// Codes one block. `a`, `l`: the blocks above and to the left with their `FInfo` (`None` if
/// outside the stripe); `q`: the component's quantization table. Returns the block's `FInfo`.
template <class I>
KJ_INLINE FInfo block(I& io, usize cls, const Arr<i64, 64>& q, const Arr<i64, 64>& rq, i16* blk, Option<Pair<const i16*, const FInfo*> > a, Option<Pair<const i16*, const FInfo*> > l, Pair<const i16*, const i16*> diag, usize luma, bool code_dc, bool code_ac) {
  // (a missing neighbour is replaced by the other one, or by zeros)
  const i16* na = a ? a->first : l ? l->first : ZERO_BLOCK.data();
  const i16* nl = l ? l->first : na;
  const i16* nal = diag.first!=nullptr ? diag.first : na;
  const i16* nar = diag.second!=nullptr ? diag.second : na;
  auto avg = [&](u8 FInfo::* f) -> usize {
               if( a&&l ) return ((usize)(a->second->*f)+(usize)(l->second->*f)+1)>>1;
               if( a ) return (usize)(a->second->*f);
               if( l ) return (usize)(l->second->*f);
               return 0;
             };
  FInfo info{};
  if( code_ac ) {
    usize actual = 0;
    if( !I::DEC ) {
      for( usize k = 0; k<49; k++ ) {
        if( blk[(usize)INTERIOR[k]]!=0 ) actual += 1;
      }
    }
    usize ctx = (cls*NNZB+(usize)NZB[avg(&FInfo::nz77)&63])*F_NLUMA+luma;
    usize hi = nz_hi.sym(io, ctx, 7, actual>>3);
    usize lo = nz_lo.sym(io, ctx*7+hi, 8, actual&7);
    usize nz77 = hi*8+lo;
    info.nz77 = (u8)nz77;
    usize rem = nz77;
    auto zbase = [cls](usize rem) -> usize {
                   return (cls*NREM+(usize)REMB[rem&63])*49*NEQ;
                 };
    usize mbase = cls*NREM8*NKZ*NEQ;
    usize zrow = zbase(rem);
    // magnitude estimate of each coefficient: a weighted sum of the same coefficient in the
    // neighbouring blocks (capped so that the sum fits; any capped one saturates the
    // bucket) and of the interior coefficients of this block coded before it, by token,
    // added as they are coded (first-row and first-column coefficients come later)
    Arr<u16, 64> est{};
    if( rem>0 ) {
      auto m = [](const i16* b, usize k) -> u16 {
                 return min<u16>(uabs16(b[k]), 4095);
               };
      for( usize k = 0; k<64; k++ ) {
        est[k] = (u16)(2*(u16)(m(na, k)+m(nl, k))+m(nal, k)+m(nar, k));
      }
    }
    usize i = 0;
    // the estimate of the next position is carried over in a register (read before this
    // position's update of it), so that it does not wait for the update to be stored
    u16 e = est[(usize)INTERIOR[0]];
    while( rem>0&&i<49 ) {
      usize pos = (usize)INTERIOR[i]&63;
      auto [np, ns] = NEXT[i];
      u16 en = est[(usize)np&63];
      usize nb = (usize)EQ[(usize)min<u16>(e, 340)];
      i32 v = (i32)blk[pos];
      if( zero.bit(io, zrow+i*NEQ+nb, (u32)(v!=0))!=0 ) {
        usize t = 1+mag.sym(io, mbase+(usize)REM8[rem&63]+(usize)IZE[i]+nb, NTOK-1, I::DEC ? (usize)0 : token(uabs32(v))-1);
        i32 x = rest(io, t, v, cls*2, None);
        if( I::DEC ) {
          blk[pos] = (i16)x;
        }
        u16 a = TMAG[t&15];
        const Arr<u8, 6>& f = FWD[i];
#pragma GCC unroll 6
        for( usize j = 0; j<6; j++ ) {
          u8 k = f[j];
          u16& e = est[(usize)k&63];
          e = (u16)(e+(u16)(a<<(u32)(j<2)));                    // wrapping_add
        }
        en = (u16)(en+(u16)(a<<ns));                // wrapping_add
        rem -= 1;
        zrow = zbase(rem);
      }
      e = en;
      i += 1;
    }
    usize nzq = (usize)NZQ8[nz77&63];
    info.nzr = edge(io, cls, 0, blk, a ? a->first : nullptr, {na, nl}, q, rq, nzq, avg(&FInfo::nzr));
    info.nzc = edge(io, cls, 1, blk, l ? l->first : nullptr, {na, nl}, q, rq, nzq, avg(&FInfo::nzc));
  }
  if( code_dc ) {
    // the mean of the edge column (row) continues the neighbour's last column (row)
    Option<i32> from_left;
    if( l ) {
      const i16* lb = l->first;
      i64 sum = 0;
      for( usize u = 1; u<8; u++ ) sum += ((i64)lb[u]*DC_FAR[u]-(i64)blk[u]*DC_NEAR[u])*q[u];
      i64 acc = (i64)lb[0]*q[0]*DC_FAR[0]+sum;
      from_left = div_round(acc, rq[0]);
    }
    Option<i32> from_above;
    if( a ) {
      const i16* ab = a->first;
      i64 sum = 0;
      for( usize v = 1; v<8; v++ ) sum += ((i64)ab[v*8]*DC_FAR[v]-(i64)blk[v*8]*DC_NEAR[v])*q[v*8];
      i64 acc = (i64)ab[0]*q[0]*DC_FAR[0]+sum;
      from_above = div_round(acc, rq[0]);
    }
    i32 pred;
    usize ub;
    if( from_left&&from_above ) {
      i32 x = *from_left, y = *from_above;
      pred = (x+y)>>1;
      ub = 1+(usize)min<u32>(bitlen(uabs32(x-y)), 6);
    } else if( from_left ) {
      pred = *from_left;
      ub = 7;
    } else if( from_above ) {
      pred = *from_above;
      ub = 7;
    } else {
      pred = 0;
      ub = 0;
    }
    u32 nz = (u32)(u8)(info.nz77+info.nzr+info.nzc);
    usize nzq;
    if( nz==0 ) {
      nzq = 0;
    } else if( nz<=3 ) {
      nzq = 1;
    } else if( nz<=10 ) {
      nzq = 2;
    } else {
      nzq = 3;
    }
    i32 d = (i32)blk[0]-pred;
    // how well the neighbours' DC was predicted
    usize dq = (usize)DCQ[avg(&FInfo::dct)&15];
    usize t = dc.sym(io, ((cls*8+ub)*4+nzq)*4+dq, NTOK, I::DEC ? (usize)0 : token(uabs32(d)));
    info.dct = (u8)t;
    i32 x = t!=0 ? rest(io, t, d, cls*2+1, None) : 0;
    if( I::DEC ) {
      blk[0] = (i16)(pred+x);
    }
  }
  return info;
}
