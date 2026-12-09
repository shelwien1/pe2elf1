// strong: SSimdOps::luma_down, included in the body of struct SSimdOps (strong_SSimdOps_x86.inc).

static KJ_INLINE Arr<i16, 64> luma_down(Arr<const Arr<i16, 64>*, 4> b, usize fx, usize fy, const Arr<i16, 64>& ql) {
  // SSE2 is part of x86-64; the blocks are eight 128-bit rows.
  auto row = [](const Arr<i16, 64>& p, usize i) -> __m128i {
               return _mm_loadu_si128((const __m128i*)p.data()+i);
             };
  __m128i lo = _mm_set1_epi16(-16383);
  __m128i hi = _mm_set1_epi16(16383);
  auto deq = [&](const Arr<i16, 64>& bb) -> M8 {
               M8 x;
               for( usize i = 0; i<8; i++ ) {
                 __m128i c = row(bb, i);
                 __m128i q = row(ql, i);
                 __m128i pl = _mm_mullo_epi16(c, q);
                 __m128i ph = _mm_mulhi_epi16(c, q);
                 __m128i p = _mm_packs_epi32(_mm_unpacklo_epi16(pl, ph), _mm_unpackhi_epi16(pl, ph));
                 x.v[i] = _mm_min_epi16(_mm_max_epi16(p, lo), hi);
               }
               return x;
             };
  // (a + 2048) >> 12 within +-16383, as in `luma_down_scalar`
  auto fin = [&](__m128i a, __m128i c) -> __m128i {
               __m128i r = _mm_set1_epi32(2048);
               __m128i p = _mm_packs_epi32(_mm_srai_epi32(_mm_add_epi32(a, r), 11), _mm_srai_epi32(_mm_add_epi32(c, r), 11));
               return _mm_max_epi16(_mm_srai_epi16(p, 1), lo);
             };
  auto col = [&](usize dx) -> M8 {
               M8 x0 = deq(*b[dx]);
               if( fy==1 ) {
                 return x0;
               }
               M8 x1 = deq(*b[fx+dx]);
               M8 il, ih;
               for( usize v = 0; v<8; v++ ) {
                 il.v[v] = _mm_unpacklo_epi16(x0.v[v], x1.v[v]);
               }
               for( usize v = 0; v<8; v++ ) {
                 ih.v[v] = _mm_unpackhi_epi16(x0.v[v], x1.v[v]);
               }
               M8 t;
               for( usize s = 0; s<8; s++ ) {
                 __m128i a = _mm_setzero_si128();
                 __m128i c = _mm_setzero_si128();
                 for( usize v = 0; v<8; v++ ) {
                   if( DOWN_V[s][v]!=0 ) {
                     __m128i k = _mm_set1_epi32(DOWN_V[s][v]);
                     a = _mm_add_epi32(a, _mm_madd_epi16(il.v[v], k));
                     c = _mm_add_epi32(c, _mm_madd_epi16(ih.v[v], k));
                   }
                 }
                 t.v[s] = fin(a, c);
               }
               return t;
             };
  auto rows = [](const M8& t) -> Arr<i16, 64> {
                Arr<i16, 64> out{};
                for( usize i = 0; i<8; i++ ) {
                  _mm_storeu_si128((__m128i*)out.data()+i, t.v[i]);
                }
                return out;
              };
  Arr<i16, 64> t0 = rows(col(0));
  if( fx==1 ) {
    return t0;
  }
  return down_h(t0, rows(col(1)));
}
