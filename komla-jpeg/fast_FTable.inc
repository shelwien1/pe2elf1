// fast: struct FTable, included by komla-jpeg.cpp inside namespace kj.

/// Distributions with their update counts.
struct FTable : CdfTable<FRate> {
  static FTable new_(usize len, usize n, const FCdf& init) {
    return FTable{{model_vec<FCdf>(len, init), model_vec<u8>(len, 0), n}};
  }

  /// (Rust: `Option<()>`; false = None)
  bool load(Slice<u8>& p) {
    for( usize z = 0; z<cdf.size()&&z<cnt.size(); z++ ) {
      FCdf& c = cdf[z];
      u8& k = cnt[z];
      usize len = 2*(this->n-1)+1;
      if( p.size()<len ) return false;
      Slice<u8> b = p.subspan(0, len);
      Slice<u8> rest = p.subspan(len);
      for( usize j = 1; j<this->n; j++ ) {
        c._0[j] = (u16)((u16)b[2*j-2]|(u16)((u16)b[2*j-1]<<8));
      }
      k = min<u8>(b[2*(this->n-1)], F_LIMIT);
      p = rest;
    }
    return true;
  }
};
