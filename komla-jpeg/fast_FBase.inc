// fast: struct FBase, included by komla-jpeg.cpp inside namespace kj.

/// SSE2 on x86-64, SIMD128 on WebAssembly, scalar elsewhere.
struct FBase {
  static KJ_INLINE usize find(const Arr<u16, 16>& c, u16 slot) {
    return cdf_find(c, slot);
  }

  static KJ_INLINE void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
#if KJ_X86
    // SSE2 is part of x86-64; all pointers address 16 u16.
    __m128i* p = (__m128i*)c.data();
    const __m128i* m = (const __m128i*)GE_MASK[j&15].data();
    const __m128i* l = (const __m128i*)lo.data();
    const __m128i* h = (const __m128i*)hi.data();
    __m128i sh = _mm_cvtsi32_si128((int)(i32)shift);
    for( usize k = 0; k<2; k++ ) {
      __m128i v = _mm_loadu_si128(p+k);
      __m128i mk = _mm_loadu_si128(m+k);
      __m128i t = _mm_or_si128(_mm_and_si128(mk, _mm_loadu_si128(h+k)), _mm_andnot_si128(mk, _mm_loadu_si128(l+k)));
      __m128i d = _mm_sra_epi16(_mm_sub_epi16(t, v), sh);
      _mm_storeu_si128(p+k, _mm_add_epi16(v, d));
    }
#else
    for( usize i = 0; i<16; i++ ) {
      u16 t = i>=j ? hi[i] : lo[i];
      i16 d = (i16)((i16)(u16)(t-c[i])>>shift);
      c[i] = (u16)(c[i]+(u16)d);
    }
#endif
  }
};
