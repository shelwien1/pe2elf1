// model: MModel::code_block, included in the body of struct MModel (model_MModel.inc).

template <class C>
void code_block(C& coder, SliceMut<SliceMut<i16> > planes, usize ci, usize bx, usize by) {
  usize w = this->planes[ci].w, sx = this->planes[ci].sx, sy = this->planes[ci].sy;
  bool luma = this->planes[ci].luma;
  KJ_TR("B %d %d %d\n", (int)ci, (int)bx, (int)by);
  usize bi = by*w+bx;
  SliceMut<SliceMut<i16> > prev = planes.subspan(0, ci);
  SliceMut<SliceMut<i16> > rest = planes.subspan(ci);
  SliceMut<i16> plane = rest[0];
  Arr<i16, 64> cur{};
  memcpy(cur.data(), plane.data()+bi*64, 64*sizeof(i16));
  auto get = [&](usize x, usize y) -> Arr<i16, 64> {
               Arr<i16, 64> b{};
               memcpy(b.data(), plane.data()+(y*w+x)*64, 64*sizeof(i16));
               return b;
             };
  bool has_a = by>0, has_l = bx>0;
  const Arr<i16, 64> a = has_a ? get(bx, by-1) : ZERO_BLOCK;
  const Arr<i16, 64> l = has_l ? get(bx-1, by) : ZERO_BLOCK;
  const Arr<i16, 64> al = has_l&&has_a ? get(bx-1, by-1) : ZERO_BLOCK;
  const Arr<i16, 64> ar = bx+1<w&&has_a ? get(bx+1, by-1) : ZERO_BLOCK;

  // chroma: statistics of the co-located luma blocks, the luma DCT at this component's
  // resolution, and predictions of every coefficient from it (and, for the second
  // chroma component, from the first) with locally fitted scales
  u32 lnz = 0, lact = 0;
  Arr<i64, 64> lc{};
  Arr<i64, 64> cc{};
  Arr<i32, 64> pc8{};
  Arr<i32, 64> pr8{};
  bool has_cc = ci==2&&this->planes[1].w==w&&this->planes[1].h==this->planes[ci].h;
  if( !luma ) {
    const Plane& lp = this->planes[0];
    usize lw = lp.w;
    u32 cnt = 0;
    Arr<i32, 64> px{};
    for( usize dy = 0; dy<sy; dy++ ) {
      for( usize dx = 0; dx<sx; dx++ ) {
        usize x = bx*sx+dx, y = by*sy+dy;
        if( x<lw&&y<lp.h ) {
          usize li = y*lw+x;
          lnz += (u32)lp.nz77[li];
          SliceMut<i16> lb = prev[0].subspan(li*64, 64);
          for( usize k = 1; k<64; k++ ) {
            lact += uabs32((i32)lb[k]);
          }
          const Arr<i16, 64>& lpix = lp.pix[li];
          for( usize yy = 0; yy<8; yy++ ) {
            for( usize xx = 0; xx<8; xx++ ) {
              px[((dy*8+yy)/sy)*8+(dx*8+xx)/sx] += (i32)lpix[yy*8+xx];
            }
          }
          cnt += 1;
        }
      }
    }
    if( cnt>0 ) {
      lnz /= cnt;
      lact /= cnt;
      i32 div = (i32)(sx*sy);
      for( i32& v : px ) {
        v /= div;
      }
      lc = this->fdct(px);
    }
    const Arr<i32, 64>& q = this->planes[ci].q;
    auto scale = [](Arr<i64, 2> own, Arr<i64, 2> g) -> i64 {
                   i64 num = own[0]+g[0]/8;
                   i64 den = own[1]+g[1]/8+1;
                   i128 s = ((i128)num*65536)/(i128)den;
                   const i128 lo = -((i128)1<<20), hi = (i128)1<<20;
                   return (i64)(s<lo ? lo : (s>hi ? hi : s));
                 };
    const Plane& pl = this->planes[ci];
    Arr<i64, 4> own{};
    const Arr<Option<usize>, 2> nbs = {has_l ? Option<usize>(bi-1) : None,
                                       has_a ? Option<usize>(bi-w) : None};
    for( const Option<usize>& nbo : nbs ) {
      if( !nbo.has_value() ) {
        continue;
      }
      usize nb = *nbo;
      for( usize j = 0; j<4; j++ ) {
        own[j] += pl.cfl[nb][j];
      }
    }
    const Arr<i64, 4> g = this->gcfl[ci];
    i64 a1 = scale({own[0], own[1]}, {g[0], g[1]});
    for( usize n = 1; n<64; n++ ) {
      pc8[n] = (i32)clamp<i64>((8*lc[n]*a1)/(65536*(i64)q[n]), -((i64)1<<20), (i64)1<<20);
    }
    if( has_cc ) {
      SliceMut<i16> cb = prev[1].subspan(bi*64, 64);
      const Arr<i32, 64>& q1 = this->planes[1].q;
      for( usize n = 1; n<64; n++ ) {
        cc[n] = (i64)cb[n]*(i64)q1[n];
      }
      i64 a2 = scale({own[2], own[3]}, {g[2], g[3]});
      for( usize n = 1; n<64; n++ ) {
        pr8[n] = (i32)clamp<i64>((8*cc[n]*a2)/(65536*(i64)q[n]), -((i64)1<<20), (i64)1<<20);
      }
    }
  }
  const Plane& p = this->planes[ci];
  const Arr<i32, 64> q = p.q;
  bool ac_on = p.ac_coded&&bx<p.ac_w&&by<p.ac_h;
  bool dc_on = p.dc_coded&&bx<p.dc_w&&by<p.dc_h;
  u32 nz_a = has_a ? (u32)p.nz77[bi-w] : 0u;
  u32 nz_l = has_l ? (u32)p.nz77[bi-1] : 0u;
  u32 cls = (u32)(!luma);
  usize ucls = (usize)cls;

  // ---- 1. nonzero count of the 7x7 block
  u32 nz_true = 0;
  for( usize n : M_INTERIOR ) {
    nz_true += (u32)(cur[n]!=0);
  }
  u32 nz77;
  if( ac_on ) {
    u32 pred;
    if( has_a&&has_l ) {
      pred = (nz_a+nz_l+1)/2;
    } else if( has_a ) {
      pred = nz_a;
    } else if( has_l ) {
      pred = nz_l;
    } else {
      pred = lnz;
    }
    u32 nz_al = has_a&&has_l ? (u32)p.nz77[bi-w-1] : 0u;
    u32 nz_ar = has_a&&bx+1<w ? (u32)p.nz77[bi-w+1] : 0u;
    // how many 7x7 coefficients the least-squares models expect to be nonzero, from the
    // neighbours alone (this block's own features still zero)
    u32 npr = 0, spr = 0;
    const Arr<i16, 64> zero{};
    for( usize j = 0; j<49; j++ ) {
      usize lsi = ucls*49+j;
      const Arr<f64, 44> x = ls_input(this->ls_feats[lsi], {&a, &l, &al, &ar, &zero}, q, lc, cc);
      usize n = M_INTERIOR[j];
      f64 prf = fabs(this->ls[lsi].predict(x)*8.0/(f64)q[n]);
      u32 pr = isfinite(prf) ? (u32)min<f64>(prf, 1e6) : 0u;
      npr += (u32)(pr>=LS_NONZERO8);
      spr += pr>>3;
    }
    KJ_TR("N %u %u\n", npr, spr);
    const Arr<u32, 5> hs = {
      pred* 2+cls,
      hash2(1, (min<u32>(nz_a, 31)<<6)|(min<u32>(nz_l, 31)<<1)|cls),
      hash2(2, (min<u32>(lnz, 49)<<8)|(mb(lact)<<4)|(cls<<3)|((u32)has_a<<1)|(u32)has_l),
      hash2(3, (nz_al<<8)|(nz_ar<<1)|cls),
      hash2(5, (npr<<10)|(mb(spr)<<6)|(nzb(pred)<<2)|cls),
    };
    nz77 = this->count(coder, nz_true, hs, 49, ucls*2+(usize)(has_a&&has_l), (usize)nzb(pred)*2+ucls);
  } else {
    nz77 = 0;
  }

  // ---- 2. interior coefficients
  u32 act_a = has_a ? (u32)this->planes[ci].act[bi-w] : 0u;
  u32 act_l = has_l ? (u32)this->planes[ci].act[bi-1] : 0u;
  u64 mask_a = has_a ? this->planes[ci].mask[bi-w] : (u64)0;
  u64 mask_l = has_l ? this->planes[ci].mask[bi-1] : (u64)0;
  u32 left = nz77;
  u32 rem = 49;
  u32 act = 0;
  u32 run = 0;
  u32 last_nz = 0;
  for( usize j = 0; j<49; j++ ) {
    usize n = M_INTERIOR[j];
    if( left==0 ) {
      for( usize j2 = j; j2<49; j2++ ) {
        cur[M_INTERIOR[j2]] = 0;
      }
      break;
    }
    usize u = n&7, v = n>>3;
    u32 k = (u32)M_ZZ[n];
    // (Rust: `val`; renamed because the coded value below is also called `val`)
    i32 va = (i32)a[n], vl = (i32)l[n], val_al = (i32)al[n], var = (i32)ar[n];
    u32 wavg = ((2u*(uabs32(va)+uabs32(vl))+uabs32(val_al)+uabs32(var))*4+3)/6;
    // only interior neighbours are known here: the first row and column come later
    i32 c1 = u>1 ? (i32)cur[n-1] : 0;
    i32 c8 = v>1 ? (i32)cur[n-8] : 0;
    i32 c9 = u>1&&v>1 ? (i32)cur[n-9] : 0;
    i32 px = has_cc ? pr8[n] : pc8[n];
    usize lsi = ucls*49+j;
    const Arr<f64, 44> x = ls_input(this->ls_feats[lsi], {&a, &l, &al, &ar, &cur}, q, lc, cc);
    i32 pls = ls_round(this->ls[lsi].predict(x)*8.0/(f64)q[n]);
    KJ_TR("L %d %d\n", (int)j, pls);
    u32 lsconf = min<u32>(mb((u32)(this->ls_err[lsi]>>5)), 7);
    i32 prev_c = j>0 ? (i32)cur[M_INTERIOR[j-1]] : 0;
    u32 tail_a = min<u32>(pop64(mask_a>>k), 7), tail_l = min<u32>(pop64(mask_l>>k), 7);
    const Arr<u32, NCTX> hs = {
      (k<<9)|(nzb(left)<<5)|(mb(wavg)<<1)|cls,
      hash2(10+k, (mb(uabs32(c1))<<12)|(mb(uabs32(c8))<<8)|(min<u32>(left, 7)<<1)|cls),
      hash2(20+k, (pb(pls)<<8)|(mb(wavg)<<3)|(min<u32>(lsconf, 3)<<1)|cls),
      hash2(30+k, (min<u32>(nz77, 49)<<8)|(min<u32>(nz77-left, 31)<<2)|cls),
      hash2(40+k, ((u32)(clip(r8(pls), 15)+16)<<10)|(nzb(left)<<5)|(lsconf<<1)|cls),
      hash2(50+k, (mb(act)<<8)|(nzb(left)<<2)|cls),
      hash2(60+k, luma ? ((mb(rem)<<8)|(min<u32>(run, 15)<<2)) : ((pb(px)<<8)|(nzb(left)<<3)|1u)),
      hash2(70+k, (min<u32>(run, 15)<<8)|(nzb(left)<<3)|cls),
      hash2(80+k, ((u32)(clip(va, 8)+8)<<15)|((u32)(clip(vl, 8)+8)<<10)|((u32)(clip(val_al, 8)+8)<<5)|cls),
      hash2(90+k, ((u32)(clip(c1, 8)+8)<<15)|((u32)(clip(c8, 8)+8)<<10)|((u32)(clip(c9, 8)+8)<<5)|cls),
      (k<<1)|cls,
      hash2(110+k, luma ? ((tail_a<<9)|(tail_l<<6)|(nzb(left)<<2)) : ((pb(pc8[n])<<8)|(pb(pr8[n])<<2)|1u)),
      hash2(120+k, (mb(act_a)<<10)|(mb(act_l)<<6)|(nzb(left)<<2)|cls),
      hash2(130+k, ((u32)(clip(prev_c, 8)+8)<<12)|(mb(last_nz)<<8)|(min<u32>(run, 15)<<2)|cls),
      hash2(140+k, (mb(uabs32(va)+uabs32(vl))<<10)|(mb(uabs32(c1)+uabs32(c8))<<6)|(nzb(left)<<2)|cls),
      hash2(150+k, (pb(pls)<<10)|(nzb(left)<<5)|(lsconf<<1)|cls),
    };
    for( usize i = 0; i<NCTX; i++ ) {
      this->tabs[i].set(hs[i]);
    }
    this->sel = {ucls, (usize)k*2+ucls, (usize)nzb(left)*4+min<usize>((usize)mb(wavg), 3)};
    this->actx = {(usize)k*2+ucls, (usize)mb(wavg)*16+(usize)nzb(left)};
    this->pred8 = luma ? 2*(i32)wavg : px;
    this->pmu8 = pls;
    this->spred8 = pls;
    this->ps8 = max<i32>(this->ls_err[lsi]/4, 2);
    this->dyn_base = PART_INTERIOR*SLOTS*DYN_B*DYN_C+min<usize>((usize)k>>3, 7);
    bool forced = left==rem;
    i32 val = this->value(coder, (i32)cur[n], !forced);
    cur[n] = (i16)val;
    this->ls[lsi].update((f64)(val*q[n]));
    track(this->ls_err[lsi], 8*val-pls);
    if( val!=0 ) {
      left -= 1;
      act += uabs32(val);
      run = 0;
      last_nz = uabs32(val);
    } else {
      run += 1;
    }
    rem -= 1;
  }

  // ---- 3. edges: first row from the block above, first column from the block to the left
  u32 nze_total = 0;
  Arr<u8, 14> eerr{};
  for( usize edge = 0; edge<2; edge++ ) {
    bool has_n = edge==0 ? has_a : has_l;
    bool has_s = edge==0 ? has_l : has_a;
    const Arr<i16, 64>& nb = edge==0 ? a : l;
    const Arr<i16, 64>& side = edge==0 ? l : a;
    auto idx = [edge](usize i) -> usize {
                 return edge==0 ? i : i*8;
               };
    // predictions of all seven coefficients of this edge (1/8 quantization steps)
    Arr<Arr<i32, 7>, 8> pr{};
    usize pcls = min<usize>(ci, 2);
    const Arr<bool, 7> avail = {has_n, has_n, has_n, has_s, !luma, has_cc, has_n||has_s};
    Arr<Pair<i32, i32>, 8> bl{};
    u32 npred = 0;
    u32 spred = 0;
    for( usize i = 1; i<8; i++ ) {
      usize n = idx(i);
      Pair<i32, i32> p12 = has_n ? this->edge_pred(cur, nb, edge, i, q) : Pair<i32, i32>(0, 0);
      i32 p1 = p12.first, p2 = p12.second;
      usize ei = (ucls*2+edge)*8+i;
      const Arr<f64, 44> x = ls_input(this->els_feats[ei], {&a, &l, &al, &ar, &cur}, q, lc, cc);
      i32 pls = ls_round(this->els[ei].predict(x)*8.0/(f64)q[n]);
      pr[i] = {p1, p2, 8*(i32)nb[n], 8*(i32)side[n], pc8[n], pr8[n], pls};
      bl[i] = blend(pr[i], avail, this->edge_err[(pcls*2+edge)*8+i]);
      npred += (u32)(uabs32(bl[i].first)>=4);
      spred += uabs32(bl[i].first)>>3;
      KJ_TR("E %d %d %d %d\n", (int)edge, (int)i, pls, bl[i].first);
    }
    u32 cnt_true = 0;
    for( usize i = 1; i<8; i++ ) {
      cnt_true += (u32)(cur[idx(i)]!=0);
    }
    u32 nb_cnt;
    if( has_n ) {
      u32 c = 0;
      for( usize i = 1; i<8; i++ ) {
        c += (u32)(nb[idx(i)]!=0);
      }
      nb_cnt = c;
    } else {
      nb_cnt = 0;
    }
    u32 cnt;
    if( ac_on ) {
      const Arr<u32, 5> hs = {
        hash2(100+(u32)edge, (nzb(nz77)<<8)|(nb_cnt<<4)|((u32)has_n<<1)|cls),
        hash2(110+(u32)edge, (npred<<8)|(mb(spred)<<2)|cls),
        hash2(120+(u32)edge, (nb_cnt<<8)|(npred<<4)|cls),
        hash2(130+(u32)edge, (nze_total<<8)|(nzb(nz77)<<2)|cls),
        hash2(140+(u32)edge, (mb(act)<<8)|(npred<<3)|cls),
      };
      cnt = this->count(coder, cnt_true, hs, 7, 4+edge*2+ucls, 24+edge*4+(usize)min<u32>(npred, 3));
    } else {
      cnt = 0;
    }
    nze_total += cnt;
    u32 left = cnt;
    const Arr<u8, 14> ea_blk = has_a ? this->planes[ci].eerr[bi-w] : Arr<u8, 14>{};
    const Arr<u8, 14> el_blk = has_l ? this->planes[ci].eerr[bi-1] : Arr<u8, 14>{};
    for( usize i = 1; i<8; i++ ) {
      usize n = idx(i);
      if( left==0 ) {
        cur[n] = 0;
        continue;
      }
      i32 p1 = pr[i][0], p2 = pr[i][1], pn = pr[i][2], ps = pr[i][3], pc = pr[i][4], pcc = pr[i][5];
      i32 px = has_cc ? pcc : pc;
      i32 pbl = bl[i].first, econf = bl[i].second;
      i32 vn = (i32)nb[n];
      u32 k = (u32)M_ZZ[n];
      i32 inner = edge==0 ? (i32)cur[n+8] : (i32)cur[n+1];
      u32 conf = min<u32>(mb((u32)(econf>>5)), 7);
      u32 lconf = min<u32>(mb((u32)ea_blk[edge*7+i-1]+(u32)el_blk[edge*7+i-1]), 15);
      const Arr<u32, NCTX> hs = {
        hash2(200+k, (pb(pbl)<<8)|(conf<<4)|(min<u32>(left, 7)<<1)|cls),
        hash2(210+k, (pb(p2)<<8)|(pb(p1)<<2)|cls),
        hash2(220+k, (pb(pbl)<<8)|(mb(uabs32(inner))<<2)|cls),
        hash2(230+k, (pb(pn)<<8)|(pb(ps)<<2)|cls),
        hash2(240+k, (nzb(nz77)<<8)|(cnt<<4)|(left<<1)|cls),
        hash2(250+k, (pb(pbl)<<8)|(lconf<<2)|cls),
        hash2(260+k, luma ? ((pb(pbl)<<6)|(mb(act)<<1)) : ((pb(px)<<8)|(pb(pbl)<<2)|1u)),
        hash2(270+k, ((u32)(clip(r8(pbl), 15)+16)<<8)|(conf<<4)|(min<u32>(left, 7)<<1)|cls),
        hash2(280+k, ((u32)(clip(vn, 8)+8)<<12)|((u32)(clip(inner, 8)+8)<<6)|cls),
        hash2(290+k, ((u32)(clip(pbl>>2, 63)+64)<<2)|cls),
        hash2(300+k, (lconf<<4)|(conf<<1)|cls),
        hash2(310+k, ((u32)(clip(r8(p1), 15)+16)<<8)|((u32)(clip(r8(p2), 15)+16)<<2)|cls),
        hash2(320+k, (pb(pbl)<<10)|(mb(edge==0 ? act_a : act_l)<<4)|(min<u32>(left, 7)<<1)|cls),
        hash2(330+k, (pb(pn)<<10)|(pb(pbl)<<4)|(min<u32>(left, 7)<<1)|cls),
        hash2(340+k, ((u32)(clip(vn, 8)+8)<<10)|(pb(pbl)<<4)|cls),
        hash2(350+k, (mb(act)<<10)|(conf<<6)|(nzb(nz77)<<2)|cls),
      };
      for( usize j = 0; j<NCTX; j++ ) {
        this->tabs[j].set(hs[j]);
      }
      this->sel = {(1+edge)*2+ucls, (usize)k*2+ucls, 48+(usize)pb(pbl)/2};
      this->actx = {128+(usize)pb(pbl)*2+ucls, 256+(usize)pb(pbl)*4+min<usize>((usize)conf, 3)};
      i32 pc_ = pr[i][6];
      this->pred8 = pc_;
      this->spred8 = pc_;
      this->pmu8 = pc_;
      this->ps8 = max<i32>(econf*12/64, 2);
      this->dyn_base = PART_EDGE*SLOTS*DYN_B*DYN_C+(usize)conf;
      i32 val = this->value(coder, (i32)cur[n], left!=8-(u32)i);
      cur[n] = (i16)val;
      if( val!=0 ) {
        left -= 1;
        act += uabs32(val);
      }
    }
    for( usize i = 1; i<8; i++ ) {
      usize n = idx(i);
      this->els[(ucls*2+edge)*8+i].update((f64)((i32)cur[n]*q[n]));
    }
    // learn the predictors' errors and record this block's prediction errors
    SliceMut<Arr<i32, 7> > errs = SliceMut<Arr<i32, 7> >(this->edge_err).subspan((pcls*2+edge)*8, 8);
    for( usize i = 1; i<8; i++ ) {
      i32 v8 = 8*(i32)cur[idx(i)];
      for( usize j = 0; j<7; j++ ) {
        if( avail[j] ) {
          track(errs[i][j], v8-pr[i][j]);
        }
      }
      eerr[edge*7+i-1] = (u8)min<u32>(uabs32(v8-bl[i].first)>>3, 255);
    }
  }

  // ---- 4. DC from the neighbours' boundary pixels and this block's AC
  const Arr<i32, 64> pix0 = this->idct(cur, q, false);
  i32 q0 = q[0];
  Arr<i32, 6> dp{};
  Arr<bool, 6> dav{};
  if( has_a ) {
    const Arr<i16, 32> ba = this->planes[ci].border[bi-w];
    i64 sg = 0, s0 = 0;
    for( usize x = 0; x<8; x++ ) {
      i64 a7 = (i64)ba[x], a6 = (i64)ba[8+x];
      i64 c0 = (i64)pix0[x], c1 = (i64)pix0[8+x];
      sg += (3*a7-a6)-(3*c0-c1);
      s0 += a7-c0;
    }
    dp[0] = (i32)(sg/(2*(i64)q0));
    dp[2] = (i32)(s0/(i64)q0);
    dav[0] = true;
    dav[2] = true;
  }
  if( has_l ) {
    const Arr<i16, 32> bl = this->planes[ci].border[bi-1];
    i64 sg = 0, s0 = 0;
    for( usize y = 0; y<8; y++ ) {
      i64 l7 = (i64)bl[16+y], l6 = (i64)bl[24+y];
      i64 c0 = (i64)pix0[y*8], c1 = (i64)pix0[y*8+1];
      sg += (3*l7-l6)-(3*c0-c1);
      s0 += l7-c0;
    }
    dp[1] = (i32)(sg/(2*(i64)q0));
    dp[3] = (i32)(s0/(i64)q0);
    dav[1] = true;
    dav[3] = true;
  }
  if( has_a||has_l ) {
    i32 da = (i32)a[0], dl = (i32)l[0], dal = (i32)al[0];
    i32 d;
    if( has_a&&has_l ) {
      i32 mx = max<i32>(da, dl), mn = min<i32>(da, dl);
      i32 g = da+dl-dal;
      d = clamp<i32>(g, mn, mx);
    } else if( has_a ) {
      d = da;
    } else {
      d = dl;
    }
    dp[4] = 8*d;
    dav[4] = true;
  }
  if( has_a||has_l ) {
    i32 b0 = blend(Slice<i32>(dp).subspan(0, 5), Slice<bool>(dav).subspan(0, 5), Slice<i32>(this->dc_err[ucls]).subspan(0, 5)).first;
    auto f = [b0](bool avail, i32 v) -> f64 {
               return avail ? (f64)v : (f64)b0;
             };
    const Arr<f64, 10> x = {
      f(dav[0], dp[0]),
      f(dav[1], dp[1]),
      f(dav[2], dp[2]),
      f(dav[3], dp[3]),
      f(dav[4], dp[4]),
      f(has_a, 8*(i32)a[0]),
      f(has_l, 8*(i32)l[0]),
      f(has_a&&has_l, 8*(i32)al[0]),
      f(has_a&&bx+1<w, 8*(i32)ar[0]),
      64.0,
    };
    f64 pr = this->dls[ucls].predict(x);
    dp[5] = isfinite(pr) ? (i32)clamp<f64>(round(pr), -1e7, 1e7) : b0;
    dav[5] = true;
  }
  const Pair<i32, i32> pe = blend(dp, dav, this->dc_err[ucls]);
  i32 pdc = pe.first, econf = pe.second;
  KJ_TR("D %d\n", pdc);
  i32 pred_dc = r8(pdc);
  i32 mx = Lim<i32>::min(), mn = Lim<i32>::max();
  for( usize j = 0; j<4; j++ ) {
    if( dav[j] ) {
      mx = max<i32>(mx, dp[j]);
      mn = min<i32>(mn, dp[j]);
    }
  }
  u32 spread = mx>=mn ? (u32)((mx-mn)>>3) : 0u;
  i32 dcv;
  if( dc_on ) {
    i32 ra = has_a ? (i32)this->planes[ci].dcres[bi-w] : 0;
    i32 rl = has_l ? (i32)this->planes[ci].dcres[bi-1] : 0;
    u32 ctxr = mb(uabs32(ra)+uabs32(rl));
    u32 conf = min<u32>(mb((u32)(econf>>5)), 15);
    u32 navail = 0;
    for( bool av : dav ) {
      navail += (u32)av;
    }
    const Arr<u32, NCTX> hs = {
      hash2(400, (mb(spread)<<8)|(conf<<3)|(min<u32>(navail, 3)<<1)|cls),
      hash2(401, (ctxr<<8)|(conf<<2)|cls),
      hash2(402, (mb(spread)<<8)|(ctxr<<2)|cls),
      hash2(403, ((u32)(clip(ra, 8)+8)<<8)|((u32)(clip(rl, 8)+8)<<2)|cls),
      hash2(404, (nzb(nz77)<<8)|(nze_total<<2)|cls),
      hash2(405, (mb(act)<<6)|(mb(spread)<<2)|cls),
      hash2(406, luma ? (conf<<1) : ((mb(lact)<<6)|(conf<<1)|1u)),
      hash2(407, ((u32)(pdc-8*pred_dc+4)<<6)|(conf<<2)|cls),
      hash2(408, ((u32)(clip(r8(dp[4])-pred_dc, 15)+16)<<6)|(conf<<2)|cls),
      hash2(409, ((u32)(clip(r8(dp[2])-pred_dc, 15)+16)<<8)|((u32)(clip(r8(dp[3])-pred_dc, 15)+16)<<2)|cls),
      hash2(410, ((u32)(clip(r8(dp[0])-pred_dc, 15)+16)<<8)|((u32)(clip(r8(dp[1])-pred_dc, 15)+16)<<2)|cls),
      hash2(411, (mb(spread)<<2)|cls),
      hash2(412, (mb(act_a+act_l)<<8)|(conf<<2)|cls),
      hash2(413, (mb(spread)<<8)|(nzb(nz77)<<4)|cls),
      hash2(414, ((u32)(pdc-8*pred_dc+4)<<8)|(mb(spread)<<2)|cls),
      hash2(415, (ctxr<<8)|(mb(act)<<2)|cls),
    };
    for( usize j = 0; j<NCTX; j++ ) {
      this->tabs[j].set(hs[j]);
    }
    this->sel = {6+ucls, 128+ucls, 64+(usize)mb(spread)};
    this->actx = {192+ucls*16+(usize)conf, 384+(usize)ctxr*2+ucls};
    this->pred8 = pdc-8*pred_dc;
    this->spred8 = this->pred8;
    this->pmu8 = pdc-8*pred_dc;
    this->ps8 = max<i32>(econf*12/64, 2);
    this->dyn_base = PART_DC*SLOTS*DYN_B*DYN_C+min<usize>((usize)conf, 7);
    i32 r = this->value(coder, (i32)cur[0]-pred_dc, true);
    i32 v = pred_dc+r;
    this->planes[ci].dcres[bi] = (i16)clamp<i32>(r, -32767, 32767);
    i32 v8 = 8*v;
    for( usize j = 0; j<6; j++ ) {
      if( dav[j] ) {
        track(this->dc_err[ucls][j], v8-dp[j]);
      }
    }
    if( dav[5] ) {
      this->dls[ucls].update((f64)v8);
    }
    dcv = v;
  } else {
    dcv = (i32)cur[0];
  }
  cur[0] = (i16)dcv;

  // ---- store
  Plane& pl = this->planes[ci];
  pl.nz77[bi] = (u8)nz77;
  pl.nze[bi] = (u8)nze_total;
  pl.eerr[bi] = eerr;
  i32 dc8 = dcv*q0;
  Arr<i16, 32> bd{};
  for( usize i = 0; i<8; i++ ) {
    bd[i] = (i16)clamp<i32>(pix0[56+i]+dc8, -32768, 32767);
    bd[8+i] = (i16)clamp<i32>(pix0[48+i]+dc8, -32768, 32767);
    bd[16+i] = (i16)clamp<i32>(pix0[i*8+7]+dc8, -32768, 32767);
    bd[24+i] = (i16)clamp<i32>(pix0[i*8+6]+dc8, -32768, 32767);
  }
  pl.border[bi] = bd;
  u64 mask = 0;
  for( usize k = 0; k<64; k++ ) {
    usize n = NATURAL[k];
    mask |= (u64)(cur[n]!=0)<<k;
  }
  pl.mask[bi] = mask;
  pl.act[bi] = (u16)min<u32>(act, 65535);
  if( !pl.pix.empty() ) {
    Arr<i16, 64>& px = pl.pix[bi];
    for( usize i = 0; i<64; i++ ) {
      px[i] = (i16)clamp<i32>(pix0[i]+dc8, -32768, 32767);
    }
  }
  if( !luma ) {
    // this block's contribution to the scales of later blocks
    Arr<i64, 4> sums{};
    for( usize n = 1; n<64; n++ ) {
      i64 c = (i64)cur[n]*(i64)q[n];
      sums[0] += (c*lc[n])>>4;
      sums[1] += (lc[n]*lc[n])>>4;
      sums[2] += (c*cc[n])>>4;
      sums[3] += (cc[n]*cc[n])>>4;
    }
    pl.cfl[bi] = sums;
    Arr<i64, 4>& g = this->gcfl[ci];
    for( usize j = 0; j<4; j++ ) {
      g[j] += sums[j]-(g[j]>>4);
    }
  }
  memcpy(plane.data()+bi*64, cur.data(), 64*sizeof(i16));
}
