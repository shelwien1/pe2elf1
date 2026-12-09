// strong: struct SCountedBits, included by komla-jpeg.cpp inside namespace kj.

/// Binary probabilities that adapt more slowly the more often they have been updated.
struct SCountedBits : CountedBits {
  static SCountedBits new_(usize len) {
    return SCountedBits{{model_vec<Bit>(len, BIT_INIT), model_vec<u8>(len, 0)}};
  }

  /// Codes bit `b` with the mean of probability `i` and probability `j` of `t2` (indices
  /// bounded by construction), `w2` quarters of it from the second (2 or 3); both adapt to it.
  template <class I>
  KJ_INLINE u32 bit2(SCountedBits& t2, I& io, usize i, usize j, u32 w2, u32 b) {
    Bit& p_ = p[i];
    u8& k = cnt[i];
    Bit& q = t2.p[j];
    u8& l = t2.cnt[j];
    u32 m = ((u32)p_+(u32)q+1)>>1;
    m = w2==3 ? (m+(u32)q+1)>>1 : m;
    Bit mb = (Bit)m;
    u32 r = io.bit(mb, b);
    KJ_ST(*this, i, r);
    KJ_ST(t2, j, r);
    adapt_counted(p_, k, r);
    adapt_counted(q, l, r);
    return r;
  }

  /// Reads the table's part of the priors file (see `build_priors`). (Option<()>: true = Some)
  bool load(Slice<u8>& pr) {
    if( pr.empty() ) {
      return false;
    }
    u8 k0 = pr[0];
    Slice<u8> rest = pr.subspan(1);
    usize nu = (p.size()+7)/8;
    if( rest.size()<nu ) {
      return false;
    }
    Slice<u8> used = rest.subspan(0, nu);
    rest = rest.subspan(nu);
    pr = rest;
    for( usize i = 0; i<p.size(); i++ ) {
      Bit& x = p[i];
      u8& k = cnt[i];
      if( ((used[i/8]>>(i%8))&1)==0 ) {
        continue;
      }
      if( pr.size()<2 ) {
        return false;
      }
      Slice<u8> b = pr.subspan(0, 2);
      x = clamp<u16>((u16)((u16)b[0]|(u16)((u16)b[1]<<8)), 1, (u16)(PROB_ONE-1));
      k = min<u8>(k0, BIT_LIMIT);
      pr = pr.subspan(2);
    }
    return true;
  }
};
