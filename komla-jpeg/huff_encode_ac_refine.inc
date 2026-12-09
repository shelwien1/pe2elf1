// huff: encode_ac_refine(), included by komla-jpeg.cpp inside namespace kj.

void encode_ac_refine(Bw& w, const Scan& s, const Codes& ac, const Arr<i16, 64>& blk, Prog& st, bool free, Choices& ch, Vec<u8>& br) {
  w.room(512+st.be.size()/2);
  u64 b = band(s.ss, s.se);
  u64 m1 = zz_mask(blk, (i16)(1<<s.al))&b;
  u64 m2 = zz_mask(blk, (i16)(2<<s.al))&b;
  u64 newly = m1&~m2;
  u32 eob = newly!=0 ? 63-lz64(newly) : 0;
  u64 mask = m1;
  u32 r = 0;
  u32 next = (u32)s.ss;
  br.clear();
  while( mask!=0 ) {
    u32 z = tz64(mask);
    r += z-next;
    next = z+1;
    while( r>15&&z<=eob ) {
      emit_eobrun(w, ac, st);
      w.sym(ac, 0xF0);
      r -= 16;
      for( u8 x : br ) {
        w.put((u32)x, 1);
      }
      br.clear();
    }
    i32 v = (i32)blk[NATURAL[(usize)z]];
    if( ((m2>>z)&1)!=0 ) {
      br.push_back((u8)((uabs32(v)>>s.al)&1));
    } else {
      emit_eobrun(w, ac, st);
      w.sym_bits(ac, (usize)((r<<4)+1), (u32)(v>=0), 1);
      for( u8 x : br ) {
        w.put((u32)x, 1);
      }
      br.clear();
      r = 0;
    }
    mask &= mask-1;
  }
  r += (u32)s.se+1-next;
  if( r>0||!br.empty() ) {
    st.eobrun += 1;
    st.be.insert(st.be.end(), br.begin(), br.end());
    bool libjpeg = st.be.size()>937;
    end_of_band(w, ac, st, free, libjpeg, ch);
  }
}
