// bytecm: struct Match, included by komla-jpeg.cpp inside namespace kj.

// Match model: the most recent earlier occurrence of the last MATCH_MIN bytes, followed for as
// long as the bytes keep repeating.
struct Match {
  SliceMut<u32> mt;
  usize ptr = 0;
  usize len = 0;

  static Match new_(u32 log) {
    return Match{model_vec<u32>((usize)1<<log, 0), 0, 0};
  }

  // Moves on to the next byte of `h` (one byte longer than at the last call).
  void next(Slice<u8> h) {
    usize n = h.size();
    if( this->len>0&&this->ptr<n ) {
      this->ptr += 1;
      this->len += 1;
    } else {
      this->len = 0;
    }
    if( n>=MATCH_MIN ) {
      u32 hv = 0;
      for( usize j = 1; j<=MATCH_MIN; j++ ) {
        hv = hv*0x2F0F3D27u+((u32)h[n-j]+1);
      }
      usize slot = (usize)(hv>>8)&(this->mt.size()-1);
      if( this->len==0 ) {
        usize cand = (usize)this->mt[slot];
        if( cand>0&&cand<n ) {
          usize l = 0;
          while( l<32&&l<cand&&h[cand-1-l]==h[n-1-l] ) {
            l += 1;
          }
          if( l>=MATCH_MIN ) {
            this->ptr = cand;
            this->len = l;
          }
        }
      }
      this->mt[slot] = (u32)n;
    }
  }

  // The predicted next byte of `h`.
  Option<u32> expected(Slice<u8> h) const {
    if( this->len>0&&this->ptr<h.size() ) {
      return (u32)h[this->ptr];
    }
    return None;
  }

  // Mixer input for bit `i` of a byte whose bits so far are `node` (with a leading 1), and
  // the match length bucket (0 without a prediction).
  KJ_INLINE Pair<i32, usize> input(Option<u32> expected, usize i, u32 node) const {
    if( expected.has_value()&&((*expected+256)>>(8-i))==node ) {
      u32 e = *expected;
      i32 conf = (i32)min<usize>(this->len, 31)*32+64;
      return {((e>>(7-i))&1)!=0 ? conf : -conf, 1+min<usize>(this->len, 15)};
    }
    return {0, 0};
  }
};
