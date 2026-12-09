// primitives: struct Mixer, included by komla-jpeg.cpp inside namespace kj.

// Gated logistic mixer: one weight vector per selector value. Integer arithmetic only
// (wrapping i32 products are exact and identical on every target).
struct Mixer {
  usize n = 0;
  SliceMut<i32> w;
  usize base = 0;
  u32 pr = 32768;
  i32 dot = 0;
  i32 lr = 0;

  static Mixer new_(usize n, usize nsets, i32 lr, i32 init_w) {
    return Mixer{n, model_vec<i32>(n*nsets, init_w), 0, 32768, 0, lr};
  }

  KJ_INLINE i32 mix(Slice<i32> x, usize set, const Tables& t) {
    this->base = set*this->n;
    usize n = this->n;
    const i32* w = this->w.data()+this->base;
    i32 s = 0;
    for( usize i = 0; i<n; i++ ) {
      s += (w[i]*x[i])>>4;
    }
    i32 d = clamp<i32>(s>>12, -2047, 2047);
    this->dot = d;
    this->pr = t.squash(d);
    return d;
  }

  KJ_INLINE void update(Slice<i32> x, u32 bit) {
    i32 err = ((i32)bit<<16)-(i32)this->pr;
    i32 e = (err*this->lr)>>14;
    usize n = this->n;
    i32* w = this->w.data()+this->base;
    for( usize i = 0; i<n; i++ ) {
      w[i] = clamp<i32>(w[i]+((x[i]*e)>>10), -W_MAX, W_MAX);
    }
  }

  void set_lr(i32 lr) {
    this->lr = lr;
  }
};
