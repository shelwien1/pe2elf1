// primitives: struct Apm, included by komla-jpeg.cpp inside namespace kj.

// Adaptive probability map (secondary estimation): refines a probability given a context,
// interpolating between 33 buckets in the stretch domain.
struct Apm {
  SliceMut<u16> t;
  usize idx = 0;
  u32 wt = 0;
  u32 rate = 0;

  static Apm new_(usize n, u32 rate, const Tables& tb) {
    SliceMut<u16> t = model_vec<u16>(n*33, 0);
    for( usize i = 0; i<n; i++ ) {
      for( usize j = 0; j<33; j++ ) {
        t[i*33+j] = (u16)min<u32>(tb.squash(((i32)j-16)*128), 65535);
      }
    }
    return Apm{move(t), 0, 0, rate};
  }

  KJ_INLINE u32 pp(i32 d, usize ctx) {
    u32 dd = (u32)(clamp<i32>(d, -2047, 2047)+2048);
    usize lo = (usize)(dd>>7);
    u32 w = dd&127;
    usize i = ctx*33+lo;
    this->idx = i;
    this->wt = w;
    return ((u32)this->t[i]*(128-w)+(u32)this->t[i+1]*w)>>7;
  }

  KJ_INLINE void update(u32 bit) {
    i32 target = bit!=0 ? 65535 : 0;
    usize i = this->idx;
    i32 w = (i32)this->wt;
    u16& a = this->t[i];
    a = (u16)((i32)a+((((target-(i32)a)*(128-w))>>7)>>this->rate));
    u16& b = this->t[i+1];
    b = (u16)((i32)b+((((target-(i32)b)*w)>>7)>>this->rate));
  }
};
