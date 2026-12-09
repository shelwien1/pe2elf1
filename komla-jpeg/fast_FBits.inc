// fast: struct FBits, included by komla-jpeg.cpp inside namespace kj.

/// Binary probabilities.
struct FBits {
  SliceMut<Bit> p;
#ifdef KJ_TRAIN
  u64* st = nullptr;
  usize train_n() const {
    return 2;
  }

#endif

  static FBits new_(usize len) {
    return FBits{model_vec<Bit>(len, BIT_INIT)};
  }

  /// Codes bit `b` with probability `i` (an index bounded by construction).
  template <class I> KJ_INLINE u32 bit(I& io, usize i, u32 b) {
    u32 r = io.bit(this->p[i], b);
    KJ_ST(*this, i, r);
    return r;
  }

  /// Loads the probabilities (each followed by an update count, unused here).
  bool load(Slice<u8>& p) {
    for( Bit& x : this->p ) {
      if( p.size()<3 ) return false;
      Slice<u8> b = p.subspan(0, 3);
      Slice<u8> rest = p.subspan(3);
      x = clamp<u16>((u16)((u16)b[0]|(u16)((u16)b[1]<<8)), 1, (u16)((u16)PROB_ONE-1));
      p = rest;
    }
    return true;
  }
};
