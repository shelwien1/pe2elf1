// strong: s_code_stripe(), included by komla-jpeg.cpp inside namespace kj.

/// Codes the blocks of one stripe in MCU-row order. `planes[c]` holds `rows[c]` block rows of
/// component c (`width[c]` blocks of 64 coefficients each): block row `by` of the stripe lives
/// in row `by % rows[c]`, so a ring of two MCU rows is enough (the decoder clears a row before
/// reusing it). `v[c]`: block rows per MCU row; `q[c]`: quantization table (natural order).
/// `emit(my, planes)` is called after every MCU row (it may fail). Returns the model at the end.
template <class I, class F>
KJ_INLINE SModel s_code_stripe(I& io, SliceMut<SliceMut<i16> > planes, Slice<usize> rows, Slice<usize> width, Slice<usize> v, Slice<Extent> ext,
                               Slice<Arr<u16, 64> > q, usize mcu_rows, F&& emit) {
  ModelScope ms;
  SModel m = SModel::new_();
  // (the tables of the stripe are model memory too)
  SliceMut<Arr<i64, 64> > qs = model_vec<Arr<i64, 64> >(q.size());
  for( usize c = 0; c<q.size(); c++ ) {
    for( usize k = 0; k<64; k++ ) {
      qs[c][k] = (i64)q[c][k];
    }
  }
  SliceMut<Arr<i64, 64> > rqs = model_vec<Arr<i64, 64> >(q.size());
  for( usize c = 0; c<q.size(); c++ ) {
    for( usize k = 0; k<64; k++ ) {
      rqs[c][k] = ((i64)1<<32)/(COS0[0]*(i64)max<u16>(q[c][k], 1));
    }
  }
  SliceMut<Pred> preds = model_vec<Pred>(q.size());
  for( usize c = 0; c<q.size(); c++ ) {
    preds[c] = Pred::new_(m.lsw, (usize)(c>0), q[c]);
  }
  // a step above 16383 saturates the dequantized luma of any nonzero coefficient anyway
  Arr<i16, 64> ql{};
  if( !q.empty() ) {
    for( usize k = 0; k<64; k++ ) {
      ql[k] = (i16)min<u16>(q[0][k], 16383);
    }
  }
  // the reciprocals of half the chroma steps, 65536 / q, as 32768 k + l (both 16-bit)
  SliceMut<Pair<Arr<i16, 64>, Arr<i16, 64> > > rcs = model_vec<Pair<Arr<i16, 64>, Arr<i16, 64> > >(q.size());
  for( usize c = 0; c<q.size(); c++ ) {
    Pair<Arr<i16, 64>, Arr<i16, 64> >& rc = rcs[c];
    for( usize k = 0; k<64; k++ ) {
      rc.first[k] = (i16)((65536/(i32)max<u16>(q[c][k], 1))>>15);
    }
    for( usize k = 0; k<64; k++ ) {
      rc.second[k] = (i16)((65536/(i32)max<u16>(q[c][k], 1))&32767);
    }
  }
  SliceMut<SliceMut<SInfo> > infos = model_vec<SliceMut<SInfo> >(width.size());
  for( usize c = 0; c<width.size(); c++ ) {
    infos[c] = model_vec<SInfo>(2*width[c], SInfo{});
  }
  using SKey = Tuple<usize, usize, usize>;
  // (at most one entry per block row of a chroma component in an MCU row; the blocks are
  // scratch model memory, released after the MCU row)
  constexpr usize NROW = 16;
  // the downsampled luma of this MCU row's chroma block rows, by (block row, width, rows per MCU)
  ArrVec<Pair<SKey, SliceMut<Arr<i16, 64> > >, NROW> down;
  // and the same requantized for a chroma quantization table, with the AC magnitude sum of
  // every block (as `SInfo::asum`)
  ArrVec<Tuple<SKey, Arr<u16, 64>, SliceMut<Arr<i16, 64> >, SliceMut<u32> >, NROW> lrefs;
  // per component, decaying sums of the AC magnitudes of its blocks and of their references
  // (`Cross::rho`), starting at a ratio of 1 for a chroma reference, 1/2 for the luma one
  SliceMut<Arr<u32, 4> > mags = model_vec<Arr<u32, 4> >(planes.size());
  for( usize c = 0; c<planes.size(); c++ ) {
    bool chroma_ref = false;
    for( usize k = 1; k<c; k++ ) {
      if( width[k]==width[c]&&v[k]==v[c] ) {
        chroma_ref = true;
        break;
      }
    }
    mags[c] = Arr<u32, 4>{chroma_ref ? (u32)1<<12 : (u32)1<<11, (u32)1<<12, (u32)1<<11, (u32)1<<12};
  }
  SliceMut<Arr<i32, 2> > gs = model_vec<Arr<i32, 2> >(planes.size(), Arr<i32, 2>{0, 0});
  for( usize my = 0; my<mcu_rows; my++ ) {
    // (what a row needs only while it is coded is scratch model memory)
    ModelMark scratch;
    down.clear();
    lrefs.clear();
    for( usize c = 0; c<planes.size(); c++ ) {
      usize cls = (usize)(c>0);
      usize w = width[c];
      Extent e = ext[c];
      usize len = w*64;
      for( usize r = 0; r<v[c]; r++ ) {
        usize by = my*v[c]+r;
        bool row_dc = e.dc&&by<e.dc_h;
        bool row_ac = e.ac&&by<e.ac_h;
        usize slot = by%rows[c];
        SliceMut<SliceMut<i16> > earlier = planes.subspan(0, c);
        SliceMut<i16> plane = planes[c];
        // a row no scan codes (padding below the image in scans of one component) is
        // cleared as well: chroma reads the luma rows at its place, which must be zero here
        // as they are for the encoder, not the rows that last used the slot
        if( I::DEC&&by>=rows[c] ) {
          fill_n(plane.begin()+(isize)(slot*len), len, (i16)0);
        }
        if( !row_dc&&!row_ac ) {
          continue;
        }
        SliceMut<i16> cur = plane.subspan(slot*len, len);
        Option<Slice<i16> > above;
        if( by>0 ) {
          usize up = (by-1)%rows[c];
          // (Rust splits the plane at the later of the two rows: with up > slot, `cur` is
          // `&mut a[slot * len..(slot + 1) * len]` of the first `up * len` coefficients, out of
          // bounds (a panic) if up == slot)
          KJ_ASSERT(!(up==slot&&len>0));
          above = Slice<i16>(plane.subspan(up*len, len));
        }
        // chroma: the luma blocks at the same place (coded before this row) at the
        // component's resolution and in half its quantization steps
        Option<usize> li;
        bool has_lref = c>0&&width[0]%w==0&&v[0]%v[c]==0&&(width[0]/w==1||width[0]/w==2)&&
                        (v[0]/v[c]==1||v[0]/v[c]==2);
        if( has_lref ) {
          for( usize d = 0; d<lrefs.size(); d++ ) {
            if( get<0>(lrefs[d])==SKey{by, w, v[c]}&&get<1>(lrefs[d])==q[c] ) {
              li = d;
              break;
            }
          }
        }
        if( has_lref&&!li ) {
          usize fx = width[0]/w, fy = v[0]/v[c];
          Option<usize> found;
          for( usize d = 0; d<down.size(); d++ ) {
            if( down[d].first==SKey{by, w, v[c]} ) {
              found = d;
              break;
            }
          }
          usize at;
          if( found ) {
            at = *found;
          } else {
            usize w0 = width[0];
            Slice<i16> luma = earlier[0];
            auto blk = [&](usize bx, usize i) -> const Arr<i16, 64>* {
                         usize dx = i%fx, dy = min<usize>(i/fx, fy-1);
                         usize s = (by*fy+dy)%rows[0];
                         return s_blk(luma.data()+(s*w0+bx*fx+dx)*64);
                       };
            SliceMut<Arr<i16, 64> > dv = model_vec<Arr<i16, 64> >(w);
            for( usize bx = 0; bx<w; bx++ ) {
              dv[bx] = luma_down({blk(bx, 0), blk(bx, 1), blk(bx, 2), blk(bx, 3)}, fx, fy, ql);
            }
            down.push_back({SKey{by, w, v[c]}, dv});
            at = down.size()-1;
          }
          const Arr<i16, 64>& rk = rcs[c].first;
          const Arr<i16, 64>& rl = rcs[c].second;
          Slice<Arr<i16, 64> > dd = down[at].second;
          SliceMut<Arr<i16, 64> > lr = model_vec<Arr<i16, 64> >(dd.size());
          for( usize i = 0; i<dd.size(); i++ ) {
            const Arr<i16, 64>& d = dd[i];
            Arr<i16, 64> o{};
            for( usize k = 0; k<64; k++ ) {
              o[k] = (i16)((i16)(d[k]*rk[k])+(i16)(((i32)d[k]*(i32)rl[k]+16384)>>15));
            }
            lr[i] = o;
          }
          SliceMut<u32> sums = model_vec<u32>(lr.size());
          for( usize i = 0; i<lr.size(); i++ ) {
            const Arr<i16, 64>& b = lr[i];
            u32 s = 0;
            for( usize k = 1; k<64; k++ ) {
              s += min<u32>(uabs32((i32)b[k]), 4095);
            }
            sums[i] = s;
          }
          lrefs.push_back({SKey{by, w, v[c]}, q[c], lr, sums});
          li = lrefs.size()-1;
        }
        Slice<Arr<i16, 64> > lref;
        Slice<u32> lsum;
        if( li ) {
          lref = get<2>(lrefs[*li]);
          lsum = get<3>(lrefs[*li]);
        }
        // and the nearest earlier chroma component with the same block grid
        Option<Slice<i16> > xrow;
        for( usize k = c; k-->1; ) {
          if( width[k]==w&&v[k]==v[c] ) {
            usize s = by%rows[k];
            xrow = Slice<i16>(earlier[k].subspan(s*len, len));
            break;
          }
        }
        // chroma: the 7x7 count of the earlier chroma component's block at the same place,
        // else the mean 7x7 count of the luma blocks there (coded before) with the bucket of
        // the luma reference's magnitude sum
        auto lsb = [&](usize bx) -> u8 {
                     if( bx<lsum.size() ) {
                       u32 s = lsum[bx];
                       return (u8)((u8)(s>=16)+(u8)(s>=64)+(u8)(s>=256));
                     }
                     return 0;
                   };
        // (scratch model memory, one per block of the row, or none)
        SliceMut<u8> hints;
        SliceMut<SInfo> xinfos;
        Option<usize> kx;
        for( usize k = c; k-->1; ) {
          if( width[k]==w&&v[k]==v[c] ) {
            kx = k;
            break;
          }
        }
        if( kx ) {
          usize k = *kx;
          xinfos = model_vec<SInfo>(w);
          copy(infos[k].begin()+(isize)((by&1)*w), infos[k].begin()+(isize)((by&1)*w+w), xinfos.begin());
          hints = model_vec<u8>(w);
          for( usize i = 0; i<w; i++ ) {
            hints[i] = (u8)(16+XNZQ[(usize)xinfos[i].nz77&63]);
          }
        } else if( c>0&&v[0]%v[c]==0&&width[0]%w==0 ) {
          usize fx = width[0]/w, fy = v[0]/v[c];
          hints = model_vec<u8>(w);
          for( usize bx = 0; bx<w; bx++ ) {
            hints[bx] = (u8)(luma_hint<SInfo>(infos[0], width[0], by, bx, fx, fy)*4+lsb(bx));
          }
        }
        SliceMut<SInfo> i0(infos[c].data(), w);
        SliceMut<SInfo> i1(infos[c].data()+w, infos[c].size()-w);
        Slice<SInfo> prev;
        SliceMut<SInfo> now;
        if( (by&1)==0 ) {
          prev = i1;
          now = i0;
        } else {
          prev = i0;
          now = i1;
        }
        for( usize bx = 0; bx<w; bx++ ) {
          bool cd = row_dc&&bx<e.dc_w;
          bool ca = row_ac&&bx<e.ac_w;
          if( !cd&&!ca ) {
            now[bx] = SInfo{};
            continue;
          }
          Arr<i16, 64>& blk = *s_blk_mut(cur.data()+bx*64);
          SNbr l;
          if( bx>0 ) {
            l = Pair<const Arr<i16, 64>*, const SInfo*>{s_blk(cur.data()+(bx-1)*64), &now[bx-1]};
          }
          SNbr a;
          if( above ) {
            a = Pair<const Arr<i16, 64>*, const SInfo*>{s_blk(above->data()+bx*64), &prev[bx]};
          }
          const Arr<i16, 64>* al = bx>0&&above ? s_blk(above->data()+(bx-1)*64) : nullptr;
          const Arr<i16, 64>* ar = bx+1<min(w, max(e.ac_w, e.dc_w))&&above ? s_blk(above->data()+(bx+1)*64) : nullptr;
          usize luma = bx<hints.size() ? (usize)hints[bx] : 0;
          const Arr<u32, 4>& mg = mags[c];
          auto rho = [](u32 sc, u32 sr) -> u32 {
                       return min<u32>((sc<<8)/(sr+1), 512);
                     };
          Arr<u32, 2> rhos = {rho(mg[0], mg[1]), rho(mg[2], mg[3])};
          const Arr<i16, 64>* lrb = bx<lref.size() ? &lref[bx] : nullptr;
          SXRef xref;
          if( xrow ) {
            xref = Tuple<const Arr<i16, 64>*, usize, const Arr<i16, 64>*, Arr<u32, 2>, Arr<i32, 2> >{s_blk(xrow->data()+bx*64), 1, lrb,
                                                                                                     rhos, gs[c]};
          } else if( lrb!=nullptr ) {
            xref = Tuple<const Arr<i16, 64>*, usize, const Arr<i16, 64>*, Arr<u32, 2>, Arr<i32, 2> >{lrb, 0, nullptr, rhos, gs[c]};
          }
          io.block();
          SInfo info = m.block(io, cls, qs[c], rqs[c], preds[c], blk, a, l, {al, ar}, luma, xref,
                               bx<xinfos.size() ? Option<SInfo>(xinfos[bx]) : None, cd, ca);
          if( xref ) {
            const Arr<i16, 64>* rr = get<0>(*xref);
            usize xc = get<1>(*xref);
            const Arr<i16, 64>* r2 = get<2>(*xref);
            Arr<i32, 2>& g = gs[c];
            g[0] = g[0]-g[0]/16+(i32)info.agree;
            g[1] = g[1]-g[1]/16+(i32)info.agree2;
            u32 own = info.asum;
            // the earlier chroma block's sum is in its SInfo if it had a reference
            u32 rs;
            if( xc==0 ) {
              rs = lsum[bx];
            } else if( bx<xinfos.size()&&!lref.empty() ) {
              rs = xinfos[bx].asum;
            } else {
              rs = 0;
              for( usize k = 1; k<64; k++ ) {
                rs += min<u32>(uabs32((i32)(*rr)[k]), 4095);
              }
            }
            Arr<u32, 4>& mgm = mags[c];
            mgm[0] = mgm[0]-(mgm[0]>>RHO_DECAY)+own;
            mgm[1] = mgm[1]-(mgm[1]>>RHO_DECAY)+rs;
            if( r2!=nullptr ) {
              mgm[2] = mgm[2]-(mgm[2]>>RHO_DECAY)+own;
              mgm[3] = mgm[3]-(mgm[3]>>RHO_DECAY)+lsum[bx];
            }
          }
          now[bx] = info;
        }
      }
    }
    emit(my, Slice<SliceMut<i16> >(planes.data(), planes.size()));
  }
  return m;
}
