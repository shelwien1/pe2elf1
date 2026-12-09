// root: crc32_combine(), included by komla-jpeg.cpp inside namespace kj.

// CRC-32 of two pieces joined, from their CRCs and the length of the second (zeros appended to
// the first by squaring the one-zero-bit operator over GF(2), as zlib does).
u32 crc32_combine(u32 crc1, u32 crc2, u64 len2) {
  auto times = [](const Arr<u32, 32>& m, u32 v) -> u32 {
                 u32 s = 0;
                 usize i = 0;
                 while( v!=0 ) {
                   if( (v&1)!=0 ) {
                     s ^= m[i];
                   }
                   v >>= 1;
                   i += 1;
                 }
                 return s;
               };
  auto square = [&](const Arr<u32, 32>& m) -> Arr<u32, 32> {
                  Arr<u32, 32> r{};
                  for( usize i = 0; i<32; i++ ) {
                    r[i] = times(m, m[i]);
                  }
                  return r;
                };
  if( len2==0 ) {
    return crc1;
  }
  Arr<u32, 32> odd{};
  odd[0] = 0xEDB88320u;
  for( usize i = 1; i<32; i++ ) {
    odd[i] = (u32)1<<(i-1);
  }
  Arr<u32, 32> even = square(odd);
  odd = square(even);
  u32 c1 = crc1;
  u64 len = len2;
  for(;; ) {
    even = square(odd);
    if( (len&1)!=0 ) {
      c1 = times(even, c1);
    }
    len >>= 1;
    if( len==0 ) {
      break;
    }
    odd = square(even);
    if( (len&1)!=0 ) {
      c1 = times(odd, c1);
    }
    len >>= 1;
    if( len==0 ) {
      break;
    }
  }
  return c1^crc2;
}
