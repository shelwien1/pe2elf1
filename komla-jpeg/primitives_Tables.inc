// primitives: struct Tables, included by komla-jpeg.cpp inside namespace kj.

struct Tables {
  Arr<u16, 4096> squash_;     // Rust field `squash` (renamed: clashes with the method `squash`)
  Arr<i16, 4096> stretch_;    // Rust field `stretch` (renamed: clashes with the method `stretch`)
  Arr<u32, 1024> recip;

  // Logistic function: stretch domain (logit * 256, clamped to +-2047) -> 16-bit probability.
  KJ_INLINE u32 squash(i32 d) const {
    usize i = (usize)(clamp<i32>(d, -2047, 2047)+2048);
    return (u32)this->squash_[i];
  }

  // Inverse of squash for a 16-bit probability.
  KJ_INLINE i32 stretch(u32 p16) const {
    return (i32)this->stretch_[(usize)(p16>>4)&4095];
  }
};
