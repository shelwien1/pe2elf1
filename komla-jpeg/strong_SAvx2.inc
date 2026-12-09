// strong: struct SAvx2, included by komla-jpeg.cpp inside namespace kj.

/// AVX2 (where the build target has it, see `STarget`). (C++: Rust's SAvx2Ops, which SAvx2
/// forwards to)
struct SAvx2 {
  static KJ_INLINE usize find(const Arr<u16, 16>& c, u16 slot) {
    return cdf_find_avx2(c, slot);
  }

  static KJ_INLINE void update(Arr<u16, 16>& c, usize j, const Arr<u16, 16>& lo, const Arr<u16, 16>& hi, u32 shift) {
    __m256i* p = (__m256i*)c.data();
    __m256i v = _mm256_loadu_si256(p);
    __m256i m = _mm256_loadu_si256((const __m256i*)GE_MASK[j&15].data());
    __m256i t = _mm256_blendv_epi8(_mm256_loadu_si256((const __m256i*)lo.data()), _mm256_loadu_si256((const __m256i*)hi.data()), m);
    // (the mask is -1 on the upward lanes: one less before the shift and one more after it)
    __m256i d = _mm256_sub_epi16(_mm256_sra_epi16(_mm256_add_epi16(_mm256_sub_epi16(t, v), m), _mm_cvtsi32_si128((int)(i32)shift)), m);
    _mm256_storeu_si256(p, _mm256_add_epi16(v, d));
  }

  static KJ_INLINE Arr<u16, 16> mean2(const Arr<u16, 16>& a, const Arr<u16, 16>& b) {
    Arr<u16, 16> r{};
    __m256i m = _mm256_avg_epu16(_mm256_loadu_si256((const __m256i*)a.data()), _mm256_loadu_si256((const __m256i*)b.data()));
    _mm256_storeu_si256((__m256i*)r.data(), m);
    return r;
  }

  static KJ_INLINE Arr<u16, 16> mean3b(const Arr<u16, 16>& a, const Arr<u16, 16>& b, const Arr<u16, 16>& c) {
    Arr<u16, 16> r{};
    __m256i vb = _mm256_loadu_si256((const __m256i*)b.data());
    __m256i bc = _mm256_avg_epu16(vb, _mm256_loadu_si256((const __m256i*)c.data()));
    // (the outer two as (x | y) - ((x ^ y) >> 1), the same: nested in the average
    // instruction's generic form they are widened to 32-bit lanes)
    __m256i va = _mm256_loadu_si256((const __m256i*)a.data());
    __m256i abc = _mm256_sub_epi16(_mm256_or_si256(va, bc), _mm256_srli_epi16(_mm256_xor_si256(va, bc), 1));
    __m256i m = _mm256_sub_epi16(_mm256_or_si256(vb, abc), _mm256_srli_epi16(_mm256_xor_si256(vb, abc), 1));
    _mm256_storeu_si256((__m256i*)r.data(), m);
    return r;
  }

  static KJ_INLINE Arr<Arr<u16, 16>, 2> mix(const Arr<u16, 16>& a, const Arr<u16, 16>& b, u16 w) {
    Arr<Arr<u16, 16>, 2> r{};
    __m256i va = _mm256_loadu_si256((const __m256i*)a.data());
    __m256i d = _mm256_sub_epi16(_mm256_loadu_si256((const __m256i*)b.data()), va);
    _mm256_storeu_si256((__m256i*)r[0].data(), _mm256_add_epi16(va, _mm256_mulhrs_epi16(d, _mm256_set1_epi16((short)(i16)w))));
    _mm256_storeu_si256((__m256i*)r[1].data(), d);
    return r;
  }

  static KJ_INLINE Arr<Arr<i32, 8>, 2> sums(const Arr<i16, 64>& x, const Arr<i16, 64>& y, Arr<const Arr<i32, 64>*, 4> w, bool rows) {
    __m256i p[2][8];
    for( usize r = 0; r<8; r++ ) {
      __m256i a = _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)(x.data()+r*8)));
      __m256i b = _mm256_cvtepi16_epi32(_mm_loadu_si128((const __m128i*)(y.data()+r*8)));
      for( usize s = 0; s<2; s++ ) {
        __m256i wa = _mm256_loadu_si256((const __m256i*)(w[s]->data()+r*8));
        __m256i wb = _mm256_loadu_si256((const __m256i*)(w[s+2]->data()+r*8));
        p[s][r] = _mm256_sub_epi32(_mm256_mullo_epi32(a, wa), _mm256_mullo_epi32(b, wb));
      }
    }
    Arr<Arr<i32, 8>, 2> out{};
    for( usize s = 0; s<2; s++ ) {
      const __m256i* q = p[s];
      __m256i v;
      if( rows ) {
        // pairwise: rows 0-3 and 4-7 by halves of the columns, then the halves
        __m256i lo = _mm256_hadd_epi32(_mm256_hadd_epi32(q[0], q[1]), _mm256_hadd_epi32(q[2], q[3]));
        __m256i hi = _mm256_hadd_epi32(_mm256_hadd_epi32(q[4], q[5]), _mm256_hadd_epi32(q[6], q[7]));
        v = _mm256_add_epi32(_mm256_permute2x128_si256(lo, hi, 0x20), _mm256_permute2x128_si256(lo, hi, 0x31));
      } else {
        v = q[0];
        for( usize r = 1; r<8; r++ ) {
          v = _mm256_add_epi32(v, q[r]);
        }
      }
      _mm256_storeu_si256((__m256i*)out[s].data(), v);
    }
    return out;
  }
};
