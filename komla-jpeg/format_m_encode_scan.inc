// format: m_encode_scan(), included by komla-jpeg.cpp inside namespace kj.

/// Regenerates the entropy-coded bytes of one scan.
template <class C>
Vec<u8> m_encode_scan(const Frame& f, const Scan& s, Slice<Vec<i16> > coefs, SideCoder<C>& side) {
  McuMap map = McuMap::new_(f, s);
  BitWriter w = BitWriter::new_(64*1024);
  Arr<i32, 4> pred{0, 0, 0, 0};
  usize rst = 0;
  Vec<usize> pw;
  pw.reserve(s.comps.size());
  for( usize ci : s.comps ) {
    pw.push_back(f.comps[ci].pw);
  }
  bool ac_scan = f.progressive&&s.ss>0;
  ProgState st{0, Vec<u8>{}};
  // For progressive AC scans: does each block emit no Huffman symbol (it can only extend a run)?
  Vec<bool> pure;
  if( ac_scan ) {
    const Vec<i16>& c = coefs[s.comps[0]];
    pure.reserve(map.count);
    for( usize m = 0; m<map.count; m++ ) {
      usize bx = m%f.comps[s.comps[0]].bw;
      usize by = m/f.comps[s.comps[0]].bw;
      Slice<i16> blk = Slice<i16>(c).subspan((by*pw[0]+bx)*64, 64);
      bool all = true;
      for( usize k = s.ss; k<=s.se; k++ ) {
        u32 a = uabs32((i32)blk[NATURAL[k]])>>s.al;
        bool ok = s.ah==0 ? a==0 : a!=1;
        if( !ok ) {
          all = false;
          break;
        }
      }
      pure.push_back(all);
    }
  }
  for( usize m = 0; m<map.count; m++ ) {
    if( s.ri>0&&m>0&&m%s.ri==0 ) {
      m_emit_eobrun(w, s, st);
      u32 n = w.pad_len();
      u32 v = side.pad(n);
      w.put(v, n);
      w.out.push_back(0xFF);
      w.out.push_back((u8)(0xD0+(u8)(rst%8)));
      rst += 1;
      pred = Arr<i32, 4>{0, 0, 0, 0};
    }
    usize interval_end = min<usize>(s.ri>0 ? (m/s.ri+1)*s.ri : map.count, map.count);
    bool free = ac_scan&&m+1<interval_end&&pure[m+1];
    // The Rust closure records the first Err and skips the remaining blocks, then returns
    // it: a `fail` out of the callback has the same effect.
    map.blocks(f, s, m, [&](usize j, usize bx, usize by) {
      usize ci = s.comps[j];
      Slice<i16> blk = Slice<i16>(coefs[ci]).subspan((by*pw[j]+bx)*64, 64);
      if( !f.progressive ) {
        m_encode_seq(w, s, j, blk, pred[j]);
      } else if( s.ss==0 ) {
        if( s.ah==0 ) {
          KJ_ASSERT(s.dc[j].has_value());
          m_encode_dc(w, *s.dc[j], (i32)blk[0]>>s.al, pred[j]);
        } else {
          w.put((u32)((i32)blk[0]>>s.al)&1u, 1);
        }
      } else if( s.ah==0 ) {
        m_encode_ac_first(w, s, blk, st, free, side);
      } else {
        m_encode_ac_refine(w, s, blk, st, free, side);
      }
    });
  }
  m_emit_eobrun(w, s, st);
  u32 n = w.pad_len();
  u32 v = side.pad(n);
  w.put(v, n);
  Vec<u8> g = side.garbage();
  w.out.insert(w.out.end(), g.begin(), g.end());
  return move(w.out);
}
