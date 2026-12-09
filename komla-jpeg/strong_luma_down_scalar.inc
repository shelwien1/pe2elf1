// strong: luma_down_scalar(), included by komla-jpeg.cpp inside namespace kj.

/// `luma_down` without SIMD instructions (every implementation computes the same integers).
inline Arr<i16, 64> luma_down_scalar(Arr<const Arr<i16, 64>*, 4> b, usize fx, usize fy, const Arr<i16, 64>& ql) {
  // 16-bit operands with 32-bit products and sums keep the passes cheap without wider SIMD;
  // y / 2 (rounded down) within +-16383 as a 16-bit saturation of y, so that it stays one
  // pack instruction when vectorized
  auto half = [](i32 y) -> i16 {
                return max<i16>((i16)((i16)clamp<i32>(y, -32768, 32767)>>1), (i16)-16383);
              };
  auto deq = [&](const Arr<i16, 64>& bb) -> Arr<i16, 64> {
               Arr<i16, 64> o{};
               for( usize k = 0; k<64; k++ ) {
                 o[k] = half(2*(i32)bb[k]*(i32)ql[k]);
               }
               return o;
             };
  // vertical pass: t[s * 8 + u] of the blocks at dx
  auto col = [&](usize dx) -> Arr<i16, 64> {
               Arr<i16, 64> x0 = deq(*b[dx]);
               if( fy==1 ) {
                 return x0;
               }
               Arr<i16, 64> x1 = deq(*b[fx+dx]);
               Arr<i16, 64> t{};
               for( usize s = 0; s<8; s++ ) {
                 Arr<i32, 8> acc{};
                 for( usize v = 0; v<8; v++ ) {
                   i32 c0 = (i32)DOWN16[s][v];
                   i32 c1 = (i32)DOWN16[s][8+v];
                   for( usize u = 0; u<8; u++ ) {
                     acc[u] += c0*(i32)x0[v*8+u]+c1*(i32)x1[v*8+u];
                   }
                 }
                 for( usize u = 0; u<8; u++ ) {
                   t[s*8+u] = half((acc[u]+2048)>>11);
                 }
               }
               return t;
             };
  Arr<i16, 64> t0 = col(0);
  if( fx==1 ) {
    return t0;
  }
  return down_h(t0, col(1));
}
