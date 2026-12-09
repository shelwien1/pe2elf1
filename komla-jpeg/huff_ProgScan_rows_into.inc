// huff: ProgScan::rows_into, included in the body of struct ProgScan (huff_ProgScan.inc).

template <class F>
KJ_INLINE void rows_into(Bw& w, const Frame& f, const Scan& s, usize my0, usize my1, bool last, F&& blk) {
  if( !units.empty() ) {
    for( usize my = my0; my<my1; my++ ) {
      for( usize mx = 0; mx<f.mcux; mx++ ) {
        restart(w, s, this->m);
        for( usize k = 0; k<units.size(); k++ ) {
          auto [j, ci, h, v] = units[k];
          const Comp& c = f.comps[ci];
          const Arr<i16, 64>& b = blk(ci, mx*c.h+h, my*c.v+v);
          w.room(64);
          if( s.ah==0 ) {
            if( !dcs[j] ) {
              fail("missing Huffman table");
            }
            encode_dc(w, *dcs[j], (i32)b[0]>>s.al, pred[j]);
          } else {
            w.put((u32)((i32)b[0]>>s.al)&1, 1);
          }
        }
        this->m += 1;
      }
    }
    return;
  }
  usize ci = s.comps[0];
  const Comp& c = f.comps[ci];
  usize r0 = min<usize>(my0*c.v, c.bh);
  usize r1 = min<usize>(my1*c.v, c.bh);
  if( s.ss==0 ) {
    for( usize by = r0; by<r1; by++ ) {
      for( usize bx = 0; bx<c.bw; bx++ ) {
        restart(w, s, this->m);
        const Arr<i16, 64>& b = blk(ci, bx, by);
        w.room(64);
        if( s.ah==0 ) {
          if( !dcs[0] ) {
            fail("missing Huffman table");
          }
          encode_dc(w, *dcs[0], (i32)b[0]>>s.al, pred[0]);
        } else {
          w.put((u32)((i32)b[0]>>s.al)&1, 1);
        }
        this->m += 1;
      }
    }
    return;
  }
  usize bw = c.bw;
  usize count = c.bw*c.bh;
  usize m0 = r0*bw;
  usize m1 = r1*bw;
  auto at = [&](usize m) -> const Arr<i16, 64>& {
              return blk(ci, m%bw, m/bw);
            };
  if( Option<Arr<i16, 64> > p = pending.take() ) {
    if( m0<m1 ) {
      ac_block(w, s, count, this->m, *p, &at(m0));
    } else if( last ) {
      ac_block(w, s, count, this->m, *p, nullptr);
    } else {
      pending = move(p);
      return;
    }
  }
  for( usize m = m0; m<m1; m++ ) {
    if( m+1<m1 ) {
      ac_block(w, s, count, m, at(m), &at(m+1));
    } else if( last ) {
      ac_block(w, s, count, m, at(m), nullptr);
    } else {
      pending = at(m);
    }
  }
}
