// strong: SModel::edge, included in the body of struct SModel (strong_SModel.inc).

/// Codes the first row (`dir` 0, continuing the block above `nbr`) or first column (`dir` 1,
/// continuing the block to the left) of a block; `pnz`: the neighbours' mean count of nonzero
/// coefficients in that edge, `nnz`: the count of `nbr` (if there is one), `lv`: the octave of
/// the summed interior magnitudes (at most 11), `ln`: that of `nbr` relative to it (2 or more
/// below, within 1, 2 or more above: 0, 1, 2). Returns its nonzero
/// count and how far its coefficients were from their extrapolations (summed, dequantized, in
/// sixteenths).
template <class I>
KJ_INLINE Pair<u8, u64> edge(I& io, usize cls, usize dir, Arr<i16, 64>& blk, const Arr<i16, 64>* nbr,
                             Pair<const Arr<i16, 64>*, const Arr<i16, 64>*> near, const Pred& pr, const Arr<i64, 64>& rq,
                             Pair<usize, usize> nzq_xe, Pair<usize, usize> lv_ln, usize pnz, usize nnz, Option<Cross>& cross) {
  usize nzq = nzq_xe.first, xe = nzq_xe.second;
  usize lv = lv_ln.first, ln = lv_ln.second;
  const Arr<i16, 64>& near0 = *near.first;
  const Arr<i16, 64>& near1 = *near.second;
  usize step = dir==0 ? 1 : 8;
  usize across = dir==0 ? 8 : 1;
  usize actual = 0;
  if( !I::DEC ) {
    for( usize i = 1; i<8; i++ ) {
      actual += (usize)(blk[i*step]!=0);
    }
  }
  // the sums of the extrapolation below for all positions at once (position 0, DC, is not
  // coded here), in 32 bits, wrapping: exact for the coefficients of 8- and 12-bit images
  Arr<Arr<i32, 8>, 2> sm{};
  if( nbr!=nullptr&&dir==0 ) {
    sm = I::L::sums(*nbr, blk, {&pr.qc, &pr.gc, &pr.qc0, &pr.gc0}, false);
  } else if( nbr!=nullptr ) {
    sm = I::L::sums(*nbr, blk, {&pr.qr, &pr.gr, &pr.qr0, &pr.gr0}, true);
  }
  const Arr<i32, 8>& e0 = sm[0];
  const Arr<i32, 8>& ed = sm[1];
  // (the weights by position and by the activity of this block and of the one continued)
  auto ge = [&](usize i) -> usize {
              return (((cls*2+dir)*8+i)*12+lv)*3+ln;
            };
  // the predictions of all positions (the errors of a position's weights move only after
  // it), and the count by their summed magnitudes
  Arr<Tuple<i32, Pair<i64, i64>, usize>, 8> pp{};
  u32 psum = 0;
  usize pc = 0;
  if( nbr!=nullptr ) {
    for( usize j = 1; j<8; j++ ) {
      pp[j] = edge_pred(eg[ge(j)], e0[j], ed[j], rq[j*step]);
      i32 x0 = get<0>(pp[j]);
      psum += uabs32((x0+8)>>4);
      pc += (usize)(((x0+8)>>4)!=0);
    }
  }
  // (luma blocks have no other component's counts; chroma has them in place of the
  // neighbours'; luma by the interior's activity in place of its count)
  usize ps = (usize)PSQ[(usize)min<u32>(bitlen(psum), 15)];
  usize ctx = cls==0 ? ((dir*12+lv)*8+pnz)*6+ps : 2*12*8*6+((dir*8+nzq)*6+ps)*NXE+xe;
  // and by the count of the block that the edge continues, the number of nonzero
  // coefficients in the interior row (column) next to the edge and the number of positions
  // predicted nonzero
  usize adjc = 0;
  for( usize i = 1; i<8; i++ ) {
    adjc += (usize)(blk[i*step+across]!=0);
  }
  usize n = nze.sym2w(nze2, nze_w, cls, io, ctx, (((cls*2+dir)*8+nnz)*8+adjc)*8+pc, 8, actual);
  usize rem = n;
  usize i = 1;
  // magnitude of the previous edge coefficient, by token (DC is coded later)
  u32 prev = 0;
  while( rem>0&&i<8 ) {
    usize pos = i*step;
    // the inverse DCT of this frequency along the edge must continue the neighbour's
    // profile at its far side
    // (the last samples, and the gradient), extrapolated by the weight that predicted
    // this position best recently
    i32 p16 = 0;
    Option<Pair<i64, i64> > accs;
    usize eb = 0;
    if( nbr!=nullptr ) {
      p16 = get<0>(pp[i]);
      accs = get<1>(pp[i]);
      usize k = get<2>(pp[i]);
      // and its recent mean error: below 2 steps, 4, 8, more
      eb = (usize)min<u32>(bitlen(eg[ge(i)][k]>>10), 3);
    }
    i32 p = clamp<i32>((p16+8)>>4, -32767, 32767);
    usize pb = pbucket(p);
    i32 v = (i32)blk[pos];
    // the interior coefficient next to it (same frequency along the edge)
    // and the next one inwards, and the previous edge coefficient
    u32 av = 2*uabs32((i32)blk[pos+across])+uabs32((i32)blk[pos+2*across])+prev;
    usize adj = (usize)AQ[(usize)min<u32>(av, 31)];
    // the same coefficient in the blocks above and to the left
    // (and in the other component)
    u32 xm = cross ? (min<u32>(uabs32((i32)(*cross->r)[pos]), 4095)*cross->rho[0]*2+128)>>8 : 0;
    usize nm = (usize)BEQ[(usize)min<u32>(uabs32((i32)near0[pos])+uabs32((i32)near1[pos])+xm, 15)];
    usize cd = (cls*2+dir)*7+i-1;
    usize zctx = (((cd*4+min<usize>(rem, 4)-1)*NPB+pb)*NAQ+adj)*NBE+nm;
    usize tp = token(uabs32(p));
    usize r4 = min<usize>(rem, 4)-1;
    // the same coefficient of the block that the prediction continues
    i16 nn = dir==0 ? near0[pos] : near1[pos];
    usize tn = min<usize>(token((u32)uabs16(nn)), 11);
    usize m1 = (((((cls*2+dir)*4+(usize)EZ[i])*NTOK+tp)*NAQ+adj)*NBE+nm)*4+eb;
    // (for chroma, the third by the other component's magnitude in place of the
    // remaining count)
    usize xt = min<usize>(token(xm), 3);
    usize r3 = cross ? xt : r4;
    usize e2 = cross ? xt : eb;
    usize m2 = ((cd*NTOK+tp)*NAQ+adj)*4+r4;
    usize m3 = ((cd*NTOK+tp)*12+tn)*4+r3;
    // (the decoder before the zero flag, so that the loads overlap it)
    usize wg = cd*4+eb;
    u16 wk = emag_w.get(wg);
    Option<Pair<SCdf, Arr<u16, 16> > > early;
    if( I::DEC ) {
      early = emag.mean_mix<typename I::L>(emag2, emag3, m1, m2, m3, wk);
    }
    // also by position, the remaining count, the block's count and the recent error of
    // the extrapolation (for chroma the other component's magnitude in its place; 3/4 of
    // the mean)
    usize z2 = ((cd*8+min<usize>(rem, 8)-1)*8+nzq)*4+e2;
    // (as many nonzero ones left as positions: all nonzero)
    if( rem==8-i||ezero.bit2(ezero2, io, zctx, z2, 3, (u32)(v!=0))!=0 ) {
      Pair<SCdf, Arr<u16, 16> > md = early ? *early : emag.mean_mix<typename I::L>(emag2, emag3, m1, m2, m3, wk);
      const SCdf& mean = md.first;
      const Arr<u16, 16>& d = md.second;
      usize t = emag.sym3(emag2, emag3, io, mean, m1, m2, m3, NTOK-1, I::DEC ? 0 : token(uabs32(v))-1);
      emag_w.learn(wg, mean, d, t, EMAG_SHIFT);
      t = 1+t;
      // the sign follows the prediction more reliably when the magnitudes agree
      usize dt = (usize)clamp<i32>((i32)t-(i32)tp, -3, 3)+3;
      // whether the extrapolations without and with the full gradient agree in sign
      usize ag = accs ? (usize)((accs->first<0)==(accs->first+8*accs->second<0)) : 0;
      // and whether the other component's sign agrees with it (and that of the same
      // coefficient in the block that the prediction continues)
      auto ectx = [&](bool pn, usize tp_, usize dt_) -> usize {
                    usize x = cross ? cross->agree(pos, pn) : 0;
                    auto ns = [&](i16 c) -> usize {
                                return c==0 ? 0 : 1+(usize)((c<0)!=pn);
                              };
                    usize full = ((((((cls*2+dir)*NTOK+tp_)*7+dt_)*4+eb)*2+ag)*9+ns(nn)*3+ns(blk[pos+across]))*2+(usize)pn;
                    return select_unpredictable<usize>(x==0, full, ESIGN_X+(x-1)*ESIGN_XC+((dir*NTOK+tp_)*7+dt_)*2+(usize)pn);
                  };
      // (the mantissa also by position and neighbourhood)
      Option<SRestSign> sign;
      Option<Pair<usize, bool> > xs;
      if( p!=0 ) {
        sign = SRestSign{ectx(p<0, tp, dt), p<0, uabs32(p16), cls* 2+dir, eb, Pair<usize, i32>{cd* NAQ+adj, (i32)nn}};
      } else if( p16!=0 ) {
        // a prediction below half a step, by sixteenths (in place of dt)
        sign = SRestSign{ectx(p16<0, 0, min<usize>((usize)uabs32(p16)-1, 6)), p16<0, uabs32(p16), cls* 2+dir, eb,
                         Pair<usize, i32>{cd* NAQ+adj, (i32)nn}};
      } else {
        if( cross ) {
          Option<Pair<usize, bool> > cp = cross->pred(pos);
          if( cp ) {
            xs = Pair<usize, bool>{NXS+cp->first, cp->second};
          }
        }
      }
      // (an escape's exponent by the octave of the prediction from 128 steps on)
      i32 x = rest(io, t, v, cls*8+(usize)min<u32>(sat_sub<u32>(bitlen(uabs32(p)), 7), 3), sign, xs);
      if( I::DEC ) {
        blk[pos] = (i16)x;
      }
      if( cross ) {
        cross->update(pos, x);
      }
      prev = (u32)TMAG[t&15];
      rem -= 1;
    } else {
      prev = 0;
    }
    if( accs ) {
      i64 b0 = accs->first, bd = accs->second;
      i64 vv = ((i64)blk[pos]<<24)-b0;
      Arr<u32, NEG>& e = eg[ge(i)];
      for( usize c = 0; c<NEG; c++ ) {
        u32 d = (u32)min<u64>(uabs64(vv-EGS[c]*bd)>>20, 1024);
        e[c] = e[c]-(e[c]>>EG_SHIFT)+d;
      }
    }
    i += 1;
  }
  u64 off = 0;
  if( nbr!=nullptr ) {
    for( usize j = 1; j<8; j++ ) {
      off += s_abs_diff64((i64)blk[j*step]<<4, (i64)get<0>(pp[j]))*(u64)pr.q[j*step];
    }
  }
  return {(u8)n, off};
}
