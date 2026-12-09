// format: m_encode_ac_refine(), included by komla-jpeg.cpp inside namespace kj.

template <class C>
void m_encode_ac_refine(BitWriter& w, const Scan& s, Slice<i16> blk, ProgState& st, bool free, SideCoder<C>& side) {
  KJ_ASSERT(s.ac[0].has_value());
  const Huff& ac = *s.ac[0];
  Arr<u32, 64> abs{};
  usize eob = 0;
  for( usize k = s.ss; k<=s.se; k++ ) {
    abs[k] = uabs32((i32)blk[NATURAL[k]])>>s.al;
    if( abs[k]==1 ) {
      eob = k;
    }
  }
  usize r = 0;
  Vec<u8> br;
  for( usize k = s.ss; k<=s.se; k++ ) {
    u32 a = abs[k];
    if( a==0 ) {
      r += 1;
      continue;
    }
    while( r>15&&k<=eob ) {
      m_emit_eobrun(w, s, st);
      w.sym(ac, 0xF0);
      r -= 16;
      for( u8 b : br ) {
        w.put((u32)b, 1);
      }
      br.clear();
    }
    if( a>1 ) {
      br.push_back((u8)(a&1));
      continue;
    }
    m_emit_eobrun(w, s, st);
    w.sym(ac, (r<<4)+1);
    w.put((u32)(blk[NATURAL[k]]>=0), 1);
    for( u8 b : br ) {
      w.put((u32)b, 1);
    }
    br.clear();
    r = 0;
  }
  if( r>0||!br.empty() ) {
    st.eobrun += 1;
    st.be.insert(st.be.end(), br.begin(), br.end());
    bool libjpeg = st.be.size()>937;
    m_end_of_band(w, s, st, free, libjpeg, side);
  }
}
