// fast: struct FAvx2, included by komla-jpeg.cpp inside namespace kj.

/// AVX2 (where the build target has it, see `FTarget`).
struct FAvx2 {
  static KJ_INLINE usize find(const Arr<u16, 16>& c, u16 slot) {
    return cdf_find_avx2(c, slot);
  }

  static KJ_INLINE void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
    __m256i* p = (__m256i*)c.data();
    __m256i v = _mm256_loadu_si256(p);
    __m256i m = _mm256_loadu_si256((const __m256i*)GE_MASK[j&15].data());
    __m256i t = _mm256_blendv_epi8(_mm256_loadu_si256((const __m256i*)lo.data()), _mm256_loadu_si256((const __m256i*)hi.data()), m);
    __m256i d = _mm256_sra_epi16(_mm256_sub_epi16(t, v), _mm_cvtsi32_si128((int)(i32)shift));
    _mm256_storeu_si256(p, _mm256_add_epi16(v, d));
  }
};
