// fast: FModel::edge, included in the body of struct FModel (fast_FModel.inc).

/// Codes the first row (`dir` 0, continuing the block above `nbr`) or first column (`dir` 1,
/// continuing the block to the left) of a block.
template <class I>
KJ_INLINE u8 edge(I& io, usize cls, usize dir, i16* blk, const i16* nbr, Pair<const i16*, const i16*> near, const Arr<i64, 64>& q, const Arr<i64, 64>& rq, usize nzq, usize pnz) {
  usize step = dir==0 ? 1 : 8;
  usize across = dir==0 ? 8 : 1;
  usize actual = 0;
  if( !I::DEC ) {
    for( usize i = 1; i<8; i++ ) {
      if( blk[i*step]!=0 ) actual += 1;
    }
  }
  usize n = nze.sym(io, ((cls*2+dir)*8+nzq)*8+pnz, 8, actual);
  usize rem = n;
  usize i = 1;
  // magnitude of the previous edge coefficient, by token (DC is coded later)
  u32 prev = 0;
  while( rem>0&&i<8 ) {
    usize pos = i*step;
    // the inverse DCT of this frequency along the edge must continue the neighbour's
    // profile at its far side
    i32 p;
    if( nbr!=nullptr ) {
      const i16* nb = nbr;
      i64 acc = (i64)nb[pos]*q[pos]*EDGE_FAR[0];
      for( usize j = 1; j<8; j++ ) {
        usize o = pos+j*across;
        acc += ((i64)nb[o]*EDGE_FAR[j]-(i64)blk[o]*EDGE_NEAR[j])*q[o];
      }
      p = div_round(acc, rq[pos]);
    } else {
      p = 0;
    }
    usize pb = pbucket(p);
    i32 v = (i32)blk[pos];
    // the interior coefficient next to it (same frequency along the edge)
    // and the next one inwards, and the previous edge coefficient
    u32 av = 2*uabs32((i32)blk[pos+across])+uabs32((i32)blk[pos+2*across])+prev;
    usize adj = (usize)AQ[(usize)min<u32>(av, 31)];
    // the same coefficient in the blocks above and to the left
    usize nm = (usize)BEQ[(usize)min<u32>(uabs32((i32)near.first[pos])+uabs32((i32)near.second[pos]), 15)];
    usize zctx = (((((cls*2+dir)*7+i-1)*4+min<usize>(rem, 4)-1)*NPB+pb)*NAQ+adj)*NBE+nm;
    if( ezero.bit(io, zctx, (u32)(v!=0))!=0 ) {
      usize tp = token(uabs32(p));
      usize t = 1+emag.sym(io, ((((cls*2+dir)*4+(usize)EZ[i])*NTOK+tp)*NAQ+adj)*NBE+nm, NTOK-1, I::DEC ? (usize)0 : token(uabs32(v))-1);
      // the sign follows the prediction more reliably when the magnitudes agree
      usize dt = (usize)clamp<i32>((i32)t-(i32)tp, -3, 3)+3;
      Option<Tuple<usize, bool, u32, usize> > sign;
      if( p!=0 ) {
        sign = Tuple<usize, bool, u32, usize>((((cls*2+dir)*NTOK+tp)*7+dt)*2+(usize)(p<0), p<0, uabs32(p), cls*2+dir);
      }
      i32 x = rest(io, t, v, cls*2, sign);
      if( I::DEC ) {
        blk[pos] = (i16)x;
      }
      prev = (u32)TMAG[t&15];
      rem -= 1;
    } else {
      prev = 0;
    }
    i += 1;
  }
  return (u8)n;
}
