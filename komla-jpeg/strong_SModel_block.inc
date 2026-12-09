// strong: SModel::block, included in the body of struct SModel (strong_SModel.inc).

/// Codes one block. `a`, `l`: the blocks above and to the left with their `SInfo` (`None` if
/// outside the stripe); `q`: the component's quantization table; `xref`: the block of an
/// earlier component at the same place, the kind of relation and the luma reference (see
/// `Cross`); `xinfo`: the `SInfo` of the earlier chroma component's block at the same place.
/// Returns the block's `SInfo`.
template <class I>
KJ_INLINE SInfo block(I& io, usize cls, const Arr<i64, 64>& q, const Arr<i64, 64>& rq, Pred& pr, Arr<i16, 64>& blk, SNbr a, SNbr l,
                      Pair<const Arr<i16, 64>*, const Arr<i16, 64>*> diag, usize luma, SXRef xref, Option<SInfo> xinfo, bool code_dc,
                      bool code_ac) {
  // (a missing neighbour is replaced by the other one, or by zeros)
  const Arr<i16, 64>* na = a ? a->first : l ? l->first : &ZERO_BLOCK;
  const Arr<i16, 64>* nl = l ? l->first : na;
  const Arr<i16, 64>* nal = diag.first!=nullptr ? diag.first : na;
  const Arr<i16, 64>* nar = diag.second!=nullptr ? diag.second : na;
  auto avg = [&](auto f) -> usize {
               if( a&&l ) {
                 return ((usize)f(*a->second)+(usize)f(*l->second)+1)>>1;
               } else if( a ) {
                 return (usize)f(*a->second);
               } else if( l ) {
                 return (usize)f(*l->second);
               }
               return 0;
             };
  SInfo info{};
  // how far the first row and the first column were from their extrapolations
  Pair<u64, u64> off = {0, 0};
  u32 isum = 0;
  if( code_ac ) {
    i32 nb = (a ? (i32)a->second->agree : 0)+(l ? (i32)l->second->agree : 0);
    i32 nb2 = (a ? (i32)a->second->agree2 : 0)+(l ? (i32)l->second->agree2 : 0);
    Option<Cross> cross;
    if( xref ) {
      Cross cr;
      cr.r = get<0>(*xref);
      cr.xc = get<1>(*xref);
      cr.rho = get<3>(*xref);
      cr.cum = 0;
      cr.nb = nb;
      cr.r2 = get<2>(*xref);
      cr.cum2 = 0;
      cr.nb2 = nb2;
      cr.g = get<4>(*xref);
      cr.own = 0;
      cross = cr;
    }
    usize actual = 0;
    if( !I::DEC ) {
      for( u8 p : INTERIOR ) {
        actual += (usize)(blk[(usize)p]!=0);
      }
    }
    // (luma blocks have no hint)
    usize nzb = (usize)NZB[avg([](const SInfo& i) {
      return i.nz77;
    })&63];
    usize ctx = cls==0 ? nzb : NNZB+nzb*S_NLUMA+luma;
    // and by the larger and the smaller of the neighbours' counts
    usize za = a ? (usize)a->second->nz77 : l ? (usize)l->second->nz77 : 0;
    usize zl = l ? (usize)l->second->nz77 : za;
    usize c2 = (cls*NNZB+(usize)NZB[max(za, zl)&63])*NNZB+(usize)NZB[min(za, zl)&63];
    usize hi = nz_hi.sym2(nz_hi2, io, ctx, c2, 7, actual>>3);
    usize lo = nz_lo.sym2w(nz_lo2, nz_lo_w, cls, io, ctx*7+hi, c2*7+hi, 8, actual&7);
    usize nz77 = hi*8+lo;
    info.nz77 = (u8)nz77;
    usize rem = nz77;
    auto zbase = [&](usize rem_) -> usize {
                   return (cls*NREM+(usize)REMB[rem_&63])*49*NEQ;
                 };
    usize mbase = cls*NREM8*NKZ*NEQ;
    usize zrow = zbase(rem);
    // magnitude estimate of each coefficient: a weighted sum of the same coefficient in the
    // neighbouring blocks (capped so that the sum fits; any capped one saturates the
    // bucket) and of the interior coefficients of this block coded before it, by token,
    // added as they are coded (first-row and first-column coefficients come later)
    Arr<u16, 64> est{};
    // the inputs of the interior value prediction (see NLSW) of each column, then of each
    // row, dequantized (in 32 bits, wrapping: exact for the coefficients of 8- and 12-bit
    // images, and they vectorize)
    Arr<Arr<i32, 4>, 8> colv{};
    Arr<Arr<i32, 4>, 8> rowv{};
    if( rem>0 ) {
      auto m = [](const Arr<i16, 64>& b, usize k) -> u16 {
                 return min<u16>(uabs16(b[k]), 4095);
               };
      for( usize k = 0; k<64; k++ ) {
        est[k] = (u16)(2*(m(*na, k)+m(*nl, k))+m(*nal, k)+m(*nar, k));
      }
      if( cross ) {
        const Cross& c = *cross;
        // min(1023, m * w >> 8) from the halves of the 16-bit products (m, w <= 4096)
        auto term = [](u16 m_, u16 w) -> u16 {
                      return min<u16>(
                        (u16)((u16)(min<u16>((u16)(((u32)m_*(u32)w)>>16), 4)<<8)|(u16)((u16)((u32)m_*(u32)w)>>8)), 1023);
                    };
        u16 w = (u16)(XW*(u16)c.rho[0]);
        for( usize k = 0; k<64; k++ ) {
          est[k] = (u16)(est[k]+term(m(*c.r, k), w));
        }
        if( c.r2!=nullptr ) {
          u16 w2 = (u16)(XW2*(u16)c.rho[1]);
          for( usize k = 0; k<64; k++ ) {
            est[k] = (u16)(est[k]+term(m(*c.r2, k), w2));
          }
        }
      }
      if( a ) {
        Arr<Arr<i32, 8>, 2> sg = I::L::sums(*a->first, ZERO_BLOCK, {&pr.qc, &pr.gc, &pr.qc0, &pr.gc0}, false);
        for( usize u = 0; u<8; u++ ) {
          colv[u] = {sg[0][u]>>12, sg[1][u]>>12, 0, 0};
        }
      }
      if( l ) {
        Arr<Arr<i32, 8>, 2> st = I::L::sums(*l->first, ZERO_BLOCK, {&pr.qr, &pr.gr, &pr.qr0, &pr.gr0}, true);
        for( usize v = 0; v<8; v++ ) {
          rowv[v] = {st[0][v]>>12, st[1][v]>>12, 0, 0};
        }
      }
    }
    usize nzq = (usize)NZQ8[nz77&63];
    usize i = 0;
    // the estimate of the next position is carried over in a register (read before this
    // position's update of it), so that it does not wait for the update to be stored
    u16 e = est[(usize)INTERIOR[0]];
    while( rem>0&&i<49 ) {
      usize pos = (usize)INTERIOR[i]&63;
      u8 np = NEXT[i].first;
      u8 ns = NEXT[i].second;
      u16 en = est[(usize)np&63];
      usize nb_ = (usize)EQ[(usize)min<u16>(e, 340)];
      i32 v = (i32)blk[pos];
      if( rem==49-i||zero.bit(io, zrow+i*NEQ+nb_, (u32)(v!=0))!=0 ) {
        usize pv = pos/8, pu = pos%8;
        Arr<i32, 4> c = colv[pu];
        Arr<i32, 4> r = rowv[pv];
        Arr<i32, 8> f = {c[0], c[1], c[2], c[3], r[0], r[1], r[2], r[3]};
        // (the references' inputs, chroma only: luma's are 0)
        Option<Pair<i32, i32> > xf;
        if( cross ) {
          xf = cross->inputs(pos, pr.q[pos]);
        }
        Arr<i32, NLSW>& w = pr.w[i];
        i64 pw = 0;
        for( usize k = 0; k<8; k++ ) {
          pw = pw+(i64)w[k]*(i64)f[k];
        }
        if( xf ) {
          pw = pw+(i64)w[8]*(i64)xf->first;
          pw = pw+(i64)w[9]*(i64)xf->second;
        }
        i64 p = pw>>16;
        u32 pa = (u32)min<u64>(uabs64(p), (u64)1<<20);
        // the magnitude by the estimate with the predicted magnitude added
        usize nm = (usize)EQ[(usize)min<u32>((u32)e+(pa>>1), 340)];
        usize m1 = mbase+(usize)REM8[rem&63]+(usize)IZE[i]+nm;
        // also by position, that bucket and the block's count (5/8 of the mean), and
        // by position, the remaining count and (chroma) the other component's scaled
        // coefficient (1/8)
        usize xt = cross ? 1+(usize)min<u32>((min<u32>(uabs32((i32)(*cross->r)[pos]), 4095)*cross->rho[0]*2+128)>>8, 3) : 0;
        usize m2 = ((cls*49+i)*NEQ+nm)*8+nzq;
        usize m3 = ((xt*2+cls)*49+i)*NREM+(usize)REMB[rem&63];
        SCdf mean = mag.mean3b<typename I::L>(mag2, mag3, m1, m2, m3);
        usize t = 1+mag.sym3(mag2, mag3, io, mean, m1, m2, m3, NTOK-1, I::DEC ? 0 : token(uabs32(v))-1);
        usize pb = min<usize>((usize)bitlen(pa>>1), NPS-1);
        // and whether the other component's sign agrees with the prediction's
        usize xr = cross ? cross->agree(pos, p<0) : 0;
        usize sc = ((usize)IZE[i]/NEQ*NPS+pb)*NSAB+(usize)SAB[t&15];
        usize sctx = select_unpredictable<usize>(xr==0, cls*ISIGN_XC+sc, ISIGN_X+(xr-1)*ISIGN_XC+sc);
        i32 x = irest(io, t, v, cls*8+(usize)min<u32>(sat_sub<u32>(bitlen(pa>>4), 7), 3), cls, sctx, p<0, pa, nb_);
        if( I::DEC ) {
          blk[pos] = (i16)x;
        }
        if( cross ) {
          cross->update(pos, x);
        }
        i32 dq = x*pr.q[pos];
#ifdef KJ_TRAIN
        if constexpr( !I::DEC ) {
          f64 xv[NLSW] = {(f64)f[0], (f64)f[1], (f64)f[2], (f64)f[3], (f64)f[4], (f64)f[5], (f64)f[6], (f64)f[7],
                          xf ? (f64)xf->first : 0.0, xf ? (f64)xf->second : 0.0};
          f64* a = train_ls(2*49*(NLSW*NLSW+NLSW))+(cls*49+i)*(NLSW*NLSW+NLSW);
          for( usize r_ = 0; r_<NLSW; r_++ ) {
            for( usize c_ = 0; c_<NLSW; c_++ ) a[r_*NLSW+c_] += xv[r_]*xv[c_];
            a[NLSW*NLSW+r_] += xv[r_]*(f64)dq;
          }
        }
#endif
        i64 e_ = ((i64)x<<20)-pw;
        // the step with the sign of the error, 0 below half a step
        i32 mu = select_unpredictable<i32>(e_<0, -pr.mu[i], pr.mu[i]);
        i32 d = select_unpredictable<i32>(uabs64(e_)>=((u64)1<<19), mu, 0);
        // d with the sign of the input, 0 for a zero input
        auto step = [&](i32& w_, i32 f_) {
                      i32 m_ = f_>>31;
                      w_ = w_+(((d^m_)-m_)& -(i32)(f_!=0));
                    };
        for( usize k = 0; k<8; k++ ) {
          step(w[k], f[k]);
        }
        if( xf ) {
          step(w[8], xf->first);
          step(w[9], xf->second);
        }
        usize k = 2+(pv&1), j = 2+(pu&1);
        colv[pu][k] = colv[pu][k]+dq;
        rowv[pv][j] = rowv[pv][j]+dq;
        u16 at = TMAG[t&15];
        const Arr<u8, 6>& fw = FWD[i];
        for( usize jj = 0; jj<6; jj++ ) {
          u16& ee = est[(usize)fw[jj]&63];
          ee = (u16)(ee+(u16)(at<<(u32)(jj<2)));
        }
        en = (u16)(en+(u16)(at<<ns));
        rem -= 1;
        zrow = zbase(rem);
      }
      e = en;
      i += 1;
    }
    // the edge's count in the earlier chroma component's block and the bucket of the edge's
    // magnitude sum in the luma reference
    auto lb = [](const Arr<i16, 64>& r, usize step) -> usize {
                u32 s = 0;
                for( usize i_ = 1; i_<8; i_++ ) {
                  s += min<u32>(uabs32((i32)r[i_*step]), 64);
                }
                return (usize)(s>=6)+(usize)(s>=16)+(usize)(s>=40);
              };
    auto xe = [&](u8 n, usize step) -> usize {
                if( cross&&!xinfo&&cross->xc==0 ) {
                  return 4+lb(*cross->r, step);
                }
                if( cross&&cross->r2!=nullptr&&xinfo ) {
                  return 8+(usize)XEQ[(usize)n&7]*4+lb(*cross->r2, step);
                }
                if( xinfo ) {
                  return 1+(usize)XEQ[(usize)n&7];
                }
                return 0;
              };
    usize xr = xe(xinfo ? xinfo->nzr : (u8)0, 1);
    usize xc = xe(xinfo ? xinfo->nzc : (u8)0, 8);
    usize zr = avg([](const SInfo& i_) {
      return i_.nzr;
    });
    usize zc = avg([](const SInfo& i_) {
      return i_.nzc;
    });
    // the octave of the summed interior magnitudes, and the neighbours' relative to it
    isum = 0;
    for( u8 k : INTERIOR ) {
      isum += uabs32((i32)blk[(usize)k]);
    }
    info.ea = (u8)bitlen(isum);
    i32 ea = (i32)info.ea;
    usize lv = min<usize>((usize)info.ea, 11);
    auto rel = [&](const SNbr& n) -> usize {
                 if( !n ) {
                   return 1;
                 }
                 return 1+(usize)((i32)n->second->ea>=ea+2)-(usize)((i32)n->second->ea<=ea-2);
               };
    Pair<u8, u64> rr = edge(io, cls, 0, blk, a ? a->first : nullptr, {na, nl}, pr, rq, {nzq, xr}, {lv, rel(a)}, zr,
                            a ? (usize)a->second->nzr&7 : zr, cross);
    u8 nzr = rr.first;
    u64 or_ = rr.second;
    Pair<u8, u64> rc = edge(io, cls, 1, blk, l ? l->first : nullptr, {na, nl}, pr, rq, {nzq, xc}, {lv, rel(l)}, zc,
                            l ? (usize)l->second->nzc&7 : zc, cross);
    u8 nzc = rc.first;
    u64 oc = rc.second;
    info.nzr = nzr;
    info.nzc = nzc;
    off = {or_, oc};
    if( cross ) {
      const Cross& c = *cross;
      info.agree = (i8)clamp<i32>(c.cum, -64, 64);
      info.agree2 = (i8)clamp<i32>(c.cum2, -64, 64);
      info.asum = c.own;
    }
  }
  if( code_dc ) {
    // the mean of the edge column (row) continues the neighbour's last column (row),
    // extrapolated by the gradient weight that predicted that side best recently
    auto side = [&](const Arr<i16, 64>& nb, usize st) -> Pair<i64, i64> {
                  i64 a0 = (i64)nb[0]*q[0]*COS7[0];
                  i64 ad = 0;
                  for( usize j = 1; j<8; j++ ) {
                    usize o = j*st;
                    i64 x = (i64)nb[o]*q[o];
                    i64 y = (i64)blk[o]*q[o];
                    a0 += x*COS7[j]-y*COS0[j];
                    ad += x*(COS7[j]-COS6[j])-y*(COS0[j]-COS1[j]);
                  }
                  return {(a0>>8)*rq[0], ((ad>>8)*rq[0])>>3};
                };
    Arr<Option<Pair<i64, i64> >, 2> sides{};
    if( l ) {
      sides[0] = side(*l->first, 1);
    }
    if( a ) {
      sides[1] = side(*a->first, 8);
    }
    u32 nz = (u32)(u8)(info.nz77+info.nzr+info.nzc);
    usize nzq = nz==0 ? 0 : nz<=3 ? 1 : nz<=10 ? 2 : 3;
    // the recent errors by class and activity (the octave of the summed AC magnitudes)
    u32 ac = 0;
    for( usize i = 1; i<8; i++ ) {
      ac += uabs32((i32)blk[i])+uabs32((i32)blk[i*8]);
    }
    info.eac = (u8)bitlen(isum+ac);
    usize ec = cls*12+min<usize>((usize)info.eac, 11);
    // (each side's gradient weight also by its block's octave relative to this one's)
    i32 eac = (i32)info.eac;
    auto rel = [&](const SNbr& n) -> usize {
                 if( !n ) {
                   return 1;
                 }
                 return 1+(usize)((i32)n->second->eac>=eac+2)-(usize)((i32)n->second->eac<=eac-2);
               };
    Arr<usize, 2> es = {ec* 6+rel(l), ec* 6+3+rel(a)};
    // both sides weighted by quarters (`w` for the left one)
    auto comb = [](Pair<Option<i32>, Option<i32> > xy, i32 w) -> Option<i32> {
                  if( xy.first&&xy.second ) {
                    return (*xy.first*w+*xy.second*(4-w)+2)>>2;
                  }
                  if( xy.first ) {
                    return *xy.first;
                  }
                  if( xy.second ) {
                    return *xy.second;
                  }
                  return None;
                };
    auto best = [](const Arr<u32, NDG>& e) -> usize {
                  u32 m = e[0]<<3;
                  for( usize c = 1; c<NDG; c++ ) {
                    m = min<u32>(m, (e[c]<<3)|(u32)c);
                  }
                  return (usize)m&7;
                };
    auto bestg = [](const Arr<u32, NDGS>& e) -> usize {
                   u32 m = e[0]<<4;
                   for( usize c = 1; c<NDGS; c++ ) {
                     m = min<u32>(m, (e[c]<<4)|(u32)c);
                   }
                   return (usize)m&15;
                 };
    Arr<Option<i32>, 2> ps{};
    for( usize s = 0; s<2; s++ ) {
      if( sides[s] ) {
        i64 a0 = sides[s]->first, ad = sides[s]->second;
        ps[s] = (i32)clamp<i64>((a0+DGS[bestg(edc[es[s]])]*ad+((i64)1<<19))>>20, -((i64)1<<20), (i64)1<<20);
      }
    }
    Pair<Option<i32>, Option<i32> > xy = {ps[0], ps[1]};
    // the weights of the sides by how this block's first column (left) and first row
    // (above) continued them
    // and as remembered by the blocks above and to the left
    u64 ml = 0, ma = 0;
    if( a&&l ) {
      ml = (u64)a->second->dcl+(u64)l->second->dcl;
      ma = (u64)a->second->dca+(u64)l->second->dca;
    }
    u64 ol = off.second+DC_MEM*ml*(u64)q[0];
    u64 oa = off.first+DC_MEM*ma*(u64)q[0];
    usize ob = 2+(usize)(4*oa<ol)+(usize)(2*oa<ol)-(usize)(4*ol<oa)-(usize)(2*ol<oa);
    usize ew = (ec*NOB+ob)*9+rel(l)*3+rel(a);
    usize kw = best(edw[ew]);
    // the median predictor from the neighbours' DC, mixed in by quarters
    Option<i32> pm;
    if( a&&l ) {
      i32 da = (i32)(*a->first)[0];
      i32 dl = (i32)(*l->first)[0];
      i32 g = da+dl-(diag.first!=nullptr ? (i32)(*diag.first)[0] : (da+dl)>>1);
      pm = clamp<i32>(g, min(da, dl), max(da, dl))<<4;
    } else if( a||l ) {
      const Arr<i16, 64>& b = a ? *a->first : *l->first;
      pm = (i32)b[0]<<4;
    }
    auto mix = [&](i32 p, i32 w) -> i32 {
                 if( pm ) {
                   return (p*(4-w)+*pm*w+2)>>2;
                 }
                 return p;
               };
    i32 pb = comb(xy, (i32)kw).value_or(0);
    usize em = ec*9+rel(l)*3+rel(a);
    // (clamped to what the rounded prediction below can represent, so that the
    // rounding `f` stays within half a step: wild extrapolations from damaged coefficients
    // must not push the sign context out of its table)
    i32 p16 = clamp<i32>(mix(pb, (i32)best(edm[em])), -(32767<<4), 32767<<4);
    usize ub;
    if( xy.first&&xy.second ) {
      ub = 1+(usize)min<u32>(bitlen(uabs32((*xy.first-*xy.second+8)>>4)), 8);
    } else if( xy.first||xy.second ) {
      ub = 10;
    } else {
      ub = 0;
    }
    i32 pred = clamp<i32>((p16+8)>>4, -32767, 32767);
    i32 d = (i32)blk[0]-pred;
    // how well the neighbours' DC was predicted
    usize dq = (usize)DCQ[avg([](const SInfo& i) {
      return i.dct;
    })&15];
    // and how far the better side was off here and nearby, in DC steps: below 1, then
    // octaves up to 256 and more
    u64 m = min(ol, oa);
    u64 step = 16*(u64)max<i64>(q[0], 1);
    usize dl = 0;
    for( usize k = 1; k<10; k++ ) {
      dl += (usize)(m>=(step<<(k-1)));
    }
    // and by the difference of the two extrapolations (and that level; this one by the
    // AC octave in place of the count)
    usize dif = xy.first&&xy.second ? token(uabs32((*xy.first-*xy.second+8)>>4)) : 15;
    usize t = dc.sym2(dc2, io, (((cls*11+ub)*4+nzq)*4+dq)*10+dl, (ec*16+dif)*10+dl, NTOK,
                      I::DEC ? 0 : token(uabs32(d)));
    info.dct = (u8)t;
    // the sign by the rounding of the prediction
    i32 f = p16-(pred<<4);
    // and by the sides of the rounded prediction the two extrapolations fall on
    auto side_of = [&](Option<i32> x) -> i32 {
                     if( !x ) {
                       return 0;
                     }
                     return (i32)(*x>(pred<<4))-(i32)(*x<(pred<<4));
                   };
    usize vote = (usize)(side_of(xy.first)+side_of(xy.second)+2);
    usize sctx = ESIGN_DC+(((cls*4+min<usize>(t, 4)-1)*5+((usize)uabs32(f)+1)/2)*5+vote)*2+(usize)(f<0);
    i32 x = t!=0 ? rest(io, t, d, cls*8+4, SRestSign{sctx, f<0, uabs32(f), 4+cls, 0, None}, None) : 0;
    if( I::DEC ) {
      blk[0] = (i16)(pred+x);
    }
    i64 v16 = (i64)blk[0]<<4;
    auto mem = [&](auto fm) -> u64 {
                 if( a&&l ) {
                   return ((u64)fm(*a->second)+(u64)fm(*l->second)+1)>>1;
                 } else if( a ) {
                   return (u64)fm(*a->second);
                 } else if( l ) {
                   return (u64)fm(*l->second);
                 }
                 return 0;
               };
    Option<i32> o0 = ps[0] ? ps[0] : ps[1];
    Option<i32> o1 = ps[1] ? ps[1] : ps[0];
    u64 el = o0 ? s_abs_diff64(v16, (i64)*o0) : 0;
    u64 ea = o1 ? s_abs_diff64(v16, (i64)*o1) : 0;
    info.dcl = (u16)min<u64>((el+mem([](const SInfo& i) {
      return i.dcl;
    }))/2, 65535);
    info.dca = (u16)min<u64>((ea+mem([](const SInfo& i) {
      return i.dca;
    }))/2, 65535);
    for( usize s = 0; s<2; s++ ) {
      if( sides[s] ) {
        i64 b0 = sides[s]->first, bd = sides[s]->second;
        i64 vv = (v16<<20)-b0;
        for( usize c = 0; c<NDGS; c++ ) {
          u32& xx = edc[es[s]][c];
          u32 dd = (u32)min<u64>(uabs64(vv-DGS[c]*bd)>>20, 1024);
          xx = xx-(xx>>DC_SHIFT)+dd;
        }
      }
    }
    if( pm ) {
      for( usize c = 0; c<NDG; c++ ) {
        u32& xx = edm[em][c];
        u32 dd = (u32)min<u64>(uabs64(v16-(i64)mix(pb, (i32)c)), 1024);
        xx = xx-(xx>>DC_SHIFT)+dd;
      }
    }
    if( xy.first&&xy.second ) {
      for( usize c = 0; c<NDG; c++ ) {
        u32& xx = edw[ew][c];
        u32 dd = (u32)min<u64>(uabs64(v16-(i64)*comb(xy, (i32)c)), 1024);
        xx = xx-(xx>>DC_SHIFT)+dd;
      }
    }
  }
  return info;
}
