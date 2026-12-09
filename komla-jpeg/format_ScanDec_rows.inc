// format: ScanDec::rows, included in the body of struct ScanDec (format_ScanDec.inc).

/// Decodes what the scan codes in frame MCU rows `my0..my1` into `planes`: the blocks of
/// every component from MCU row `top` on, `pw` blocks per row.
void rows(const Frame& f, const Scan& s, usize my0, usize my1, usize top, SliceMut<SliceMut<i16> > planes) {
  usize& done = this->m;
  usize m0;
  usize m1;
  if( map.interleaved ) {
    m0 = my0*f.mcux;
    m1 = my1*f.mcux;
  } else {
    const Comp& c = f.comps[s.comps[0]];
    m0 = min<usize>(my0*c.v, c.bh)*c.bw;
    m1 = min<usize>(my1*c.v, c.bh)*c.bw;
  }
  if( m0!=done ) {
    fail("scan rows out of order");
  }
  Arr<usize, 4> pw{};
  Arr<usize, 4> first{};
  for( usize j = 0; j<s.comps.size(); j++ ) {
    usize ci = s.comps[j];
    pw[j] = f.comps[ci].pw;
    first[j] = top*f.comps[ci].v;
  }
  for( usize m = m0; m<m1; m++ ) {
    if( s.ri>0&&m>0&&m%s.ri==0 ) {
      if( eobrun>0 ) {
        fail("end-of-band run crosses a restart marker");
      }
      auto [pad, ones] = r.align();
      side.pads.push_back(pad);
      side.pads_not_ones |= !ones;
      bool ff = r.pos<r.seg.size()&&r.seg[r.pos]==0xFF;
      bool rn = r.pos+1<r.seg.size()&&r.seg[r.pos+1]==(u8)(0xD0+(u8)(rst%8));
      if( !ff||!rn ) {
        fail("missing or unexpected restart marker");
      }
      r.pos += 2;
      rst += 1;
      pred = Arr<i32, 4>{0, 0, 0, 0};
    }
    // The Rust closure records the first Err and skips the remaining blocks, then returns
    // it: a `fail` out of the callback has the same effect.
    map.blocks(f, s, m, [&](usize j, usize bx, usize by) {
      usize off = ((by-first[j])*pw[j]+bx)*64;
      SliceMut<i16> blk = planes[s.comps[j]].subspan(off, 64);
      if( !f.progressive ) {
        decode_seq(r, s, j, blk, pred[j]);
      } else if( s.ss==0 ) {
        if( s.ah==0 ) {
          decode_dc_first(r, s, j, blk, pred[j]);
        } else {
          if( r.bits(1)!=0 ) {
            blk[0] = (i16)(blk[0]|(i16)((i16)1<<s.al));
          }
        }
      } else if( s.ah==0 ) {
        decode_ac_first(r, s, blk, eobrun, side.eob_end);
      } else {
        decode_ac_refine(r, s, blk, eobrun, side.eob_end);
      }
    });
  }
  done = m1;
}
