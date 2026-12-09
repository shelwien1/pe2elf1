// fast: struct FCountedBits, included by komla-jpeg.cpp inside namespace kj.

/// Binary probabilities that adapt more slowly the more often they have been updated.
struct FCountedBits : CountedBits {
  static FCountedBits new_(usize len) {
    return FCountedBits{{model_vec<Bit>(len, BIT_INIT), model_vec<u8>(len, 0)}};
  }

  bool load(Slice<u8>& p) {
    for( usize z = 0; z<this->p.size()&&z<cnt.size(); z++ ) {
      Bit& x = this->p[z];
      u8& k = cnt[z];
      if( p.size()<3 ) return false;
      Slice<u8> b = p.subspan(0, 3);
      Slice<u8> rest = p.subspan(3);
      x = clamp<u16>((u16)((u16)b[0]|(u16)((u16)b[1]<<8)), 1, (u16)((u16)PROB_ONE-1));
      k = min<u8>(b[2], BIT_LIMIT);
      p = rest;
    }
    return true;
  }
};
