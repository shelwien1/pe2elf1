// strong: struct SSimdOps, included by komla-jpeg.cpp inside namespace kj.

struct SSimdOps {
  static KJ_INLINE usize find(const Arr<u16, 16>& c, u16 slot) {
    return cdf_find(c, slot);
  }

  static KJ_INLINE void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
    for( usize i = 0; i<16; i++ ) {
      u16 t = i>=j ? hi[i] : lo[i];
      i16 k = i>=j ? (i16)1 : (i16)0;
      i16 d = (i16)((i16)((i16)((i16)(u16)(t-c[i])-k)>>shift)+k);
      c[i] = (u16)(c[i]+(u16)d);
    }
  }

  static KJ_INLINE Arr<u16, 16> mean2(const Arr<u16, 16>& a, const Arr<u16, 16>& b) {
    Arr<u16, 16> r{};
    for( usize i = 0; i<16; i++ ) {
      r[i] = (u16)(((u32)a[i]+(u32)b[i]+1)>>1);
    }
    return r;
  }

  static KJ_INLINE Arr<u16, 16> mean3b(const Arr<u16, 16>& a, const Arr<u16, 16>& b, const Arr<u16, 16>& c) {
    Arr<u16, 16> r{};
    for( usize i = 0; i<16; i++ ) {
      u32 bc = ((u32)b[i]+(u32)c[i]+1)>>1;
      r[i] = (u16)(((u32)b[i]+(((u32)a[i]+bc+1)>>1)+1)>>1);
    }
    return r;
  }

  static KJ_INLINE Arr<Arr<u16, 16>, 2> mix(const Arr<u16, 16>& a, const Arr<u16, 16>& b, u16 w) {
    Arr<Arr<u16, 16>, 2> r{};
    for( usize i = 0; i<16; i++ ) {
      r[1][i] = (u16)(b[i]-a[i]);
      r[0][i] = (u16)(a[i]+(u16)(((i32)(i16)r[1][i]*(i32)w+(1<<14))>>15));
    }
    return r;
  }

  static KJ_INLINE Arr<i16, 64> luma_down(Arr<const Arr<i16, 64>*, 4> b, usize fx, usize fy, const Arr<i16, 64>& ql) {
    return luma_down_scalar(b, fx, fy, ql);
  }
};
