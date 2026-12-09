// fast: f_code_stripe(), included by komla-jpeg.cpp inside namespace kj.

/// Codes the blocks of one stripe in MCU-row order. `planes[c]` holds `rows[c]` block rows of
/// component c (`width[c]` blocks of 64 coefficients each): block row `by` of the stripe lives
/// in row `by % rows[c]`, so a ring of two MCU rows is enough (the decoder clears a row before
/// reusing it). `v[c]`: block rows per MCU row; `q[c]`: quantization table (natural order).
/// `emit(my, planes)` is called after every MCU row (it may fail).
template <class I, class F>
KJ_INLINE FModel f_code_stripe(I& io, SliceMut<SliceMut<i16> > planes, Slice<usize> rows, Slice<usize> width, Slice<usize> v, Slice<Extent> ext, Slice<Arr<u16, 64> > q, usize mcu_rows, F&& emit) {
  ModelScope ms;
  FModel m = FModel::new_();
  // (the tables of the stripe are model memory too)
  SliceMut<Arr<i64, 64> > qs = model_vec<Arr<i64, 64> >(q.size());
  for( usize c = 0; c<q.size(); c++ ) {
    for( usize k = 0; k<64; k++ ) qs[c][k] = (i64)q[c][k];
  }
  SliceMut<Arr<i64, 64> > rqs = model_vec<Arr<i64, 64> >(q.size());
  for( usize c = 0; c<q.size(); c++ ) {
    for( usize k = 0; k<64; k++ ) rqs[c][k] = ((i64)1<<32)/(COS0[0]*(i64)max<u16>(q[c][k], 1));
  }
  SliceMut<SliceMut<FInfo> > infos = model_vec<SliceMut<FInfo> >(width.size());
  for( usize c = 0; c<width.size(); c++ ) infos[c] = model_vec<FInfo>(2*width[c], FInfo{});
  for( usize my = 0; my<mcu_rows; my++ ) {
    // (what a row needs only while it is coded is scratch model memory)
    ModelMark scratch;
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
        // a row no scan codes is cleared as well, so that the decoder's planes hold zeros
        // there as the encoder's do
        if( I::DEC&&by>=rows[c] ) {
          SliceMut<i16> z = planes[c].subspan(slot*len, len);
          fill(z.begin(), z.end(), (i16)0);
        }
        if( !row_dc&&!row_ac ) {
          continue;
        }
        SliceMut<i16> cur = planes[c].subspan(slot*len, len);
        const i16* above = nullptr;
        if( by>0 ) {
          usize up = (by-1)%rows[c];
          // (Rust splits the plane at the later of the two rows: with up > slot, `cur` is
          // `&mut a[slot * len..(slot + 1) * len]` of the first `up * len` coefficients, out of
          // bounds (a panic) if up == slot)
          KJ_ASSERT(!(up==slot&&len>0));
          above = planes[c].subspan(up*len, len).data();
        }
        // chroma: mean 7x7 count of the luma blocks at the same place (coded before)
        SliceMut<u8> hints;
        if( c>0&&v[0]%v[c]==0&&width[0]%w==0 ) {
          usize fx = width[0]/w, fy = v[0]/v[c];
          hints = model_vec<u8>(w);
          for( usize bx = 0; bx<w; bx++ ) {
            hints[bx] = luma_hint<FInfo>(infos[0], width[0], by, bx, fx, fy);
          }
        }
        FInfo* i0 = infos[c].data();
        FInfo* i1 = infos[c].data()+w;
        const FInfo* prev;
        FInfo* now;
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
            now[bx] = FInfo{};
            continue;
          }
          i16* blk = cur.data()+bx*64;
          Option<Pair<const i16*, const FInfo*> > l;
          if( bx>0 ) l = Pair<const i16*, const FInfo*>(cur.data()+(bx-1)*64, &now[bx-1]);
          Option<Pair<const i16*, const FInfo*> > a;
          if( above!=nullptr ) a = Pair<const i16*, const FInfo*>(above+bx*64, &prev[bx]);
          const i16* al = bx>0&&above!=nullptr ? above+(bx-1)*64 : nullptr;
          const i16* ar = bx+1<min<usize>(w, max<usize>(e.ac_w, e.dc_w))&&above!=nullptr ? above+(bx+1)*64 : nullptr;
          usize luma = bx<hints.size() ? (usize)hints[bx] : 0;
          io.block();
          FInfo info = m.block(io, cls, qs[c], rqs[c], blk, a, l, Pair<const i16*, const i16*>(al, ar), luma, cd, ca);
          now[bx] = info;
        }
      }
    }
    emit(my, Slice<SliceMut<i16> >(planes.data(), planes.size()));
  }
  return m;
}
