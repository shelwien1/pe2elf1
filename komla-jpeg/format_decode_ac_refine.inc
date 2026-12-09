// format: decode_ac_refine(), included by komla-jpeg.cpp inside namespace kj.

void decode_ac_refine(BitReader& r, const Scan& s, SliceMut<i16> blk, u32& eobrun, Vec<bool>& ends) {
  i32 p1 = (i32)1<<s.al;
  i32 m1 = -p1;
  usize k = s.ss;
  auto refine = [&](BitReader& r, i16& c) {
                  if( r.bits(1)!=0&&((i32)c&p1)==0 ) {
                    c = (i16)((i32)c+(c>=0 ? p1 : m1));
                  }
                };
  if( eobrun==0 ) {
    KJ_ASSERT(s.ac[0].has_value());
    const Huff& ac = *s.ac[0];
    while( k<=s.se ) {
      u32 rs = (u32)r.huff(ac);
      i32 run = (i32)(rs>>4);
      u32 size = rs&15;
      i32 newv = 0;
      if( size!=0 ) {
        if( size!=1 ) {
          fail("bad refinement code");
        }
        newv = r.bits(1)!=0 ? p1 : m1;
      } else if( run!=15 ) {
        eobrun = ((u32)1<<run)+r.bits((u32)run);
        break;
      }
      for(;; ) {
        i16& c = blk[NATURAL[k]];
        if( c!=0 ) {
          refine(r, c);
        } else {
          run -= 1;
          if( run<0 ) {
            break;
          }
        }
        k += 1;
        if( k>s.se ) {
          break;
        }
      }
      if( newv!=0 ) {
        if( k>s.se ) {
          fail("coefficient index out of range");
        }
        blk[NATURAL[k]] = (i16)newv;
      }
      k += 1;
    }
  }
  if( eobrun>0 ) {
    while( k<=s.se ) {
      i16& c = blk[NATURAL[k]];
      if( c!=0 ) {
        refine(r, c);
      }
      k += 1;
    }
    eobrun -= 1;
    ends.push_back(eobrun==0);
  }
}
