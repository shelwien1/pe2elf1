// strong: struct SSimdOps, included by komla-jpeg.cpp inside namespace kj.

struct SSimdOps {
  static KJ_INLINE usize find(const Arr<u16, 16>& c, u16 slot) {
    return cdf_find(c, slot);
  }

  static KJ_INLINE void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
    // SSE2 is part of x86-64; all pointers address 16 u16.
    __m128i* p = (__m128i*)c.data();
    const __m128i* m = (const __m128i*)GE_MASK[j&15].data();
    const __m128i* l = (const __m128i*)lo.data();
    const __m128i* h = (const __m128i*)hi.data();
    __m128i sh = _mm_cvtsi32_si128((int)(i32)shift);
    for( usize jj = 0; jj<2; jj++ ) {
      __m128i v = _mm_loadu_si128(p+jj);
      __m128i mk = _mm_loadu_si128(m+jj);
      __m128i t = _mm_or_si128(_mm_and_si128(mk, _mm_loadu_si128(h+jj)), _mm_andnot_si128(mk, _mm_loadu_si128(l+jj)));
      __m128i d = _mm_sub_epi16(_mm_sra_epi16(_mm_add_epi16(_mm_sub_epi16(t, v), mk), sh), mk);
      _mm_storeu_si128(p+jj, _mm_add_epi16(v, d));
    }
  }

  static KJ_INLINE Arr<u16, 16> mean2(const Arr<u16, 16>& a, const Arr<u16, 16>& b) {
    Arr<u16, 16> r{};
    // SSE2 is part of x86-64; all pointers address 16 u16.
    const __m128i* pa = (const __m128i*)a.data();
    const __m128i* pb = (const __m128i*)b.data();
    __m128i* pr = (__m128i*)r.data();
    for( usize j = 0; j<2; j++ ) {
      _mm_storeu_si128(pr+j, _mm_avg_epu16(_mm_loadu_si128(pa+j), _mm_loadu_si128(pb+j)));
    }
    return r;
  }

  /// `v` as it is, but opaque to the compiler, which would otherwise widen nested averages to
  /// 32-bit lanes (several times the work).
  static KJ_INLINE __m128i opaque(__m128i v) {
    // the instruction is empty.
    __asm__ ("" : "+x" (v));
    return v;
  }

  static KJ_INLINE Arr<u16, 16> mean3b(const Arr<u16, 16>& a, const Arr<u16, 16>& b, const Arr<u16, 16>& c) {
    Arr<u16, 16> r{};
    // SSE2 is part of x86-64; all pointers address 16 u16.
    const __m128i* pa = (const __m128i*)a.data();
    const __m128i* pb = (const __m128i*)b.data();
    const __m128i* pc = (const __m128i*)c.data();
    __m128i* pr = (__m128i*)r.data();
    for( usize j = 0; j<2; j++ ) {
      __m128i vb = _mm_loadu_si128(pb+j);
      __m128i bc = opaque(_mm_avg_epu16(vb, _mm_loadu_si128(pc+j)));
      _mm_storeu_si128(pr+j, _mm_avg_epu16(vb, opaque(_mm_avg_epu16(_mm_loadu_si128(pa+j), bc))));
    }
    return r;
  }

  static KJ_INLINE Arr<Arr<u16, 16>, 2> mix(const Arr<u16, 16>& a, const Arr<u16, 16>& b, u16 w) {
    Arr<Arr<u16, 16>, 2> r{};
    // SSE2 is part of x86-64; all pointers address 16 u16.
    const __m128i* pa = (const __m128i*)a.data();
    const __m128i* pb = (const __m128i*)b.data();
    __m128i* pr = (__m128i*)r[0].data();
    __m128i* pd = (__m128i*)r[1].data();
    __m128i vw = _mm_set1_epi16((short)(i16)w);
    for( usize j = 0; j<2; j++ ) {
      __m128i va = _mm_loadu_si128(pa+j);
      __m128i d = _mm_sub_epi16(_mm_loadu_si128(pb+j), va);
      // ((b - a) w + 2^14) >> 15 from the high and the low halves of the products
      __m128i lo = _mm_srli_epi16(_mm_add_epi16(_mm_srli_epi16(_mm_mullo_epi16(d, vw), 14), _mm_set1_epi16(1)), 1);
      _mm_storeu_si128(pr+j, _mm_add_epi16(va, _mm_add_epi16(_mm_slli_epi16(_mm_mulhi_epi16(d, vw), 1), lo)));
      _mm_storeu_si128(pd+j, d);
    }
    return r;
  }

  #include "strong_SSimdOps_x86_M8.inc"

  #include "strong_SSimdOps_x86_luma_down.inc"
};
