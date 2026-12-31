// md5.inc -- MD5 (RFC 1321), for an ICC profile's ID (version 33: the MD5
// of the profile with its flags, rendering intent and ID zeroed, ICC.1
// 7.2.18). (Included by pjpg.inc, inside namespace pj, before coro.inc.)
const u32 kMd5K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a,
    0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
    0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
    0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8,
    0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
    0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
    0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92,
    0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
    0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};
const u8 kMd5S[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};

// one 64-byte block into the state h
static void md5_block(u32 h[4], const u8* p) {
  u32 w[16];
  for (int i = 0; i < 16; i++) w[i] = (u32)p[4 * i] | (u32)p[4 * i + 1] << 8 | (u32)p[4 * i + 2] << 16 | (u32)p[4 * i + 3] << 24;
  u32 a = h[0], b = h[1], c = h[2], d = h[3];
  for (int i = 0; i < 64; i++) {
    u32 f;
    int g;
    if (i < 16)
      f = (b & c) | (~b & d), g = i;
    else if (i < 32)
      f = (d & b) | (~d & c), g = (5 * i + 1) & 15;
    else if (i < 48)
      f = b ^ c ^ d, g = (3 * i + 5) & 15;
    else
      f = c ^ (b | ~d), g = (7 * i) & 15;
    const u32 x = a + f + kMd5K[i] + w[g];
    const int s = kMd5S[(i >> 4) * 4 + (i & 3)];
    a = d, d = c, c = b, b += x << s | x >> (32 - s);
  }
  h[0] += a, h[1] += b, h[2] += c, h[3] += d;
}

// the ID an ICC profile of n bytes (128 or more) at p would have: the MD5
// of its bytes, those of its flags (44-47), rendering intent (64-67) and
// ID (84-99) taken as 0
static void icc_md5(const u8* p, u32 n, u8 id[16]) {
  u32 h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  u8 b[128];
  memcpy(b, p, 128);
  memset(b + 44, 0, 4), memset(b + 64, 0, 4), memset(b + 84, 0, 16);
  md5_block(h, b), md5_block(h, b + 64);
  u32 o = 128;
  for (; n - o >= 64; o += 64) md5_block(h, p + o);
  const u32 r = n - o;
  memset(b, 0, 128);
  memcpy(b, p + o, r);
  b[r] = 0x80;
  const u32 e = r < 56 ? 64 : 128;  // (the padded tail: one block or two)
  const u64 bits = (u64)n * 8;
  for (int k = 0; k < 8; k++) b[e - 8 + k] = (u8)(bits >> 8 * k);
  md5_block(h, b);
  if (e == 128) md5_block(h, b + 64);
  for (int k = 0; k < 16; k++) id[k] = (u8)(h[k >> 2] >> 8 * (k & 3));
}
