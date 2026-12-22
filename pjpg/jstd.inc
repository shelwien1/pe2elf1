// jstd.inc -- the standard tables of JPEG (ITU T.81 Annex K) that encoders
// write unchanged: the four Huffman tables of K.3, and the two quantization
// tables of K.1 as the IJG library scales them by a quality of 1 to 100.
// A header blob names such a table in a few bits instead of its bytes
// (coro.inc, code_blob()), and the parser takes the Huffman ones for a
// scan's table 0 or 1 that no DHT defined (make_derived()). (Included by
// pjpg.inc, inside namespace pj, before the parser.)

// a DHT table's bytes after its Tc/Th byte: the 16 counts, then the values;
// [class][0 luminance, 1 chrominance]
struct jstd_huff {
  const u8* p;
  int n;
};
static const u8 jstd_dc_l[28] = {0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const u8 jstd_dc_c[28] = {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const u8 jstd_ac_l[178] = {
    0,    2,    1,    3,    3,    2,    4,    3,    5,    5,    4,    4,    0,    0,    1,    0x7d, 0x01, 0x02,
    0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32,
    0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09,
    0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39,
    0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63,
    0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85,
    0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
    0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4,
    0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};
static const u8 jstd_ac_c[178] = {
    0,    2,    1,    2,    4,    4,    3,    4,    7,    5,    4,    4,    0,    1,    2,    0x77, 0x00, 0x01,
    0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81,
    0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16,
    0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38,
    0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a,
    0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83,
    0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3,
    0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3,
    0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};
static const jstd_huff jstd_huffs[2][2] = {{{jstd_dc_l, 28}, {jstd_dc_c, 28}}, {{jstd_ac_l, 178}, {jstd_ac_c, 178}}};

// the quantization tables of K.1 (natural order): luminance, chrominance
static const u8 jstd_q[2][64] = {
    {16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,  14, 13, 16, 24, 40,  57,
     69, 56, 14, 17, 22,  29,  51,  87,  80, 62, 18, 22, 37,  56,  68,  109, 103, 77, 24, 35, 55, 64,
     81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99},
    {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99,
     99, 99, 47, 66, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
     99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99}};
// a DQT table's 64 bytes (zigzag order) as the IJG library writes them for
// base table b at quality q (jpeg_quality_scaling(), baseline: at most 255)
static void jstd_qtab(int b, int q, u8* out) {
  int s = q < 50 ? 5000 / q : 200 - 2 * q;
  for (int k = 0; k < 64; k++) {
    int v = ((int)jstd_q[b][jpeg_natural_order[k]] * s + 50) / 100;
    out[k] = (u8)(v < 1 ? 1 : v > 255 ? 255 : v);
  }
}
// the same with 16-bit values (Pq 1: 128 bytes, each value's high byte
// first), as the IJG library writes them when not forced to baseline (at
// most 32767; it writes a table so if a value is above 255)
static void jstd_qtab16(int b, int q, u8* out) {
  int s = q < 50 ? 5000 / q : 200 - 2 * q;
  for (int k = 0; k < 64; k++) {
    int v = ((int)jstd_q[b][jpeg_natural_order[k]] * s + 50) / 100;
    v = v < 1 ? 1 : v > 32767 ? 32767 : v;
    out[2 * k] = (u8)(v >> 8), out[2 * k + 1] = (u8)v;
  }
}

// (version 96) mozjpeg's table sets and jpegli's tables (qtab.inc,
// written by tools/genqt.cpp)
#include "qtab.inc"
// (version 96) the quantization tables a DQT segment names: 1 to 200 the
// IJG library's (K.1's table (v - 1) / 100 at quality (v - 1) % 100 + 1,
// as above), 201 to 1800 mozjpeg's table sets 1 to 8 (luminance, then
// chrominance; its cjpeg's default is set 3) scaled the same way
// (jpeg_add_quant_table()), 1801 to 2400 jpegli's at quality 1 to 100 (Y,
// Cb, Cr of 4:2:0, then of any other sampling; jpegli_set_quality() gives
// its Cr table to both chroma components, cjpegli's jpegli_set_distance()
// all three their own). The value of table v - 1 (i) at natural place n,
// at most mx
enum { kQtNamed = 2400 };
static int jstd_qval(int i, int n, int mx) {
  const int t = i / 100, q = i % 100 + 1;
  int x;
  if (t < 18) {
    const int s = q < 50 ? 5000 / q : 200 - 2 * q;
    x = ((int)(t < 2 ? jstd_q[t][n] : jstd_mq[(t - 2) >> 1][(t - 2) & 1][n]) * s + 50) / 100;
  } else
    x = jstd_jq[t - 18][q - 1][n];
  return x < 1 ? 1 : x > mx ? mx : x;
}
// table v's DQT bytes (zigzag order; 16-bit values, high byte first, if
// w16); false if v names none
static bool jstd_qnamed(i64 v, bool w16, u8* out) {
  if (v < 1 || v > kQtNamed) return false;
  for (int k = 0; k < 64; k++) {
    const int x = jstd_qval((int)v - 1, jpeg_natural_order[k], w16 ? 32767 : 255);
    if (w16)
      out[2 * k] = (u8)(x >> 8), out[2 * k + 1] = (u8)x;
    else
      out[k] = (u8)x;
  }
  return true;
}
// compressing: the first name of a table whose DQT bytes are p (16-bit
// values if w16), or of one whose values (natural order) are q[64] at most
// 255; 0 if none
static i64 jstd_qfind(const u8* p, bool w16, const int* q = nullptr) {
  const int mx = q || !w16 ? 255 : 32767;
  for (int i = 0; i < kQtNamed; i++) {
    int k = 0;
    for (; k < 64; k++) {
      const int n = jpeg_natural_order[k], x = jstd_qval(i, n, mx);
      if (q ? x != q[n] : w16 ? x != (p[2 * k] << 8 | p[2 * k + 1]) : x != p[k]) break;
    }
    if (k == 64) return i + 1;
  }
  return 0;
}

// libjpeg's optimal Huffman table for symbol counts f[256] (jchuff.c,
// jpeg_gen_optimal_table, as libjpeg 6b to 9 and libjpeg-turbo have it):
// what an encoder that optimizes its tables writes for a scan. Into out:
// the 16 counts, then the symbols; returns their number (0: no symbol)
static int jstd_optimal(const u32* f, u8* out) {
  enum { MAX_CLEN = 32 };
  i64 freq[257];
  int codesize[257], others[257], bits[MAX_CLEN + 1];
  int nz = 0;
  for (int i = 0; i < 256; i++) freq[i] = f[i], nz += f[i] != 0;
  if (!nz) return 0;
  freq[256] = 1;  // the reserved code point: no code of all ones
  for (int i = 0; i <= 256; i++) codesize[i] = 0, others[i] = -1;
  for (int i = 0; i <= MAX_CLEN; i++) bits[i] = 0;
  for (;;) {
    // the two smallest nonzero counts, ties to the larger symbol
    int c1 = -1, c2 = -1;
    i64 v = 1000000000;
    for (int i = 0; i <= 256; i++)
      if (freq[i] && freq[i] <= v) v = freq[i], c1 = i;
    v = 1000000000;
    for (int i = 0; i <= 256; i++)
      if (freq[i] && freq[i] <= v && i != c1) v = freq[i], c2 = i;
    if (c2 < 0) break;
    freq[c1] += freq[c2];
    freq[c2] = 0;
    codesize[c1]++;
    while (others[c1] >= 0) c1 = others[c1], codesize[c1]++;
    others[c1] = c2;
    codesize[c2]++;
    while (others[c2] >= 0) c2 = others[c2], codesize[c2]++;
  }
  for (int i = 0; i <= 256; i++)
    if (codesize[i]) {
      if (codesize[i] > MAX_CLEN) return 0;  // (libjpeg: an error)
      bits[codesize[i]]++;
    }
  // no code longer than 16 bits
  int i = MAX_CLEN;
  for (; i > 16; i--)
    while (bits[i] > 0) {
      int j = i - 2;
      while (bits[j] == 0) j--;
      bits[i] -= 2;
      bits[i - 1]++;
      bits[j + 1] += 2;
      bits[j]--;
    }
  while (bits[i] == 0) i--;
  bits[i]--;  // the reserved code point's
  for (int l = 1; l <= 16; l++) out[l - 1] = (u8)bits[l];
  int p = 0;
  for (int l = 1; l <= MAX_CLEN; l++)
    for (int s = 0; s <= 255; s++)
      if (codesize[s] == l) out[16 + p++] = (u8)s;
  return p;
}
// (version 97) jpegli's optimal table for symbol counts f[256] (its
// huffman.cc CreateHuffmanTree(), brotli's, over the 256 symbols and a 257th
// of count 1 that keeps the all-ones code unused): the leaves by count, the
// larger symbol first among equal counts; two queues, a leaf before a node
// of the same count; if a code is longer than 16 bits, again with every
// count raised to at least 1, 3, 7, ... Into out as jstd_optimal() puts its
// table; the number of symbols (0: none)
static int jstd_jpegli(const u32* f, u8* out) {
  u32 cnt[257];
  int nz = 0;
  for (int i = 0; i < 256; i++) cnt[i] = f[i], nz += f[i] != 0;
  if (!nz) return 0;
  cnt[256] = 1;
  struct Nd {
    u64 c;
    int l, r;  // (a leaf: l -1, r its symbol)
  };
  Nd t[2 * 257 + 2];
  u8 depth[257];
  int st[2 * 257 + 2], sl[2 * 257 + 2];
  for (u64 lim = 1;; lim *= 2) {
    int n = 0;
    for (int i = 256; i >= 0; i--)
      if (cnt[i]) t[n++] = Nd{cnt[i] > lim - 1 ? cnt[i] : lim - 1, -1, i};
    for (int a = 1; a < n; a++) {  // (count ascending, symbol descending)
      const Nd x = t[a];
      int b = a - 1;
      while (b >= 0 && (t[b].c > x.c || (t[b].c == x.c && t[b].r < x.r))) t[b + 1] = t[b], b--;
      t[b + 1] = x;
    }
    for (int i = 0; i < 257; i++) depth[i] = 0;
    const u64 inf = ~(u64)0 >> 1;
    int sz = n;
    t[sz++] = Nd{inf, -1, -1};
    t[sz++] = Nd{inf, -1, -1};
    for (int i = 0, j = n + 1, k = n - 1; k; k--) {  // (the parents from n + 1)
      const int a = t[i].c <= t[j].c ? i++ : j++;
      const int b = t[i].c <= t[j].c ? i++ : j++;
      t[sz - 1] = Nd{t[a].c + t[b].c, a, b};
      t[sz++] = Nd{inf, -1, -1};
    }
    int sp = 0, mx = 0;
    st[sp] = 2 * n - 1, sl[sp++] = 0;
    while (sp) {
      sp--;
      const int q = st[sp], lv = sl[sp];
      if (t[q].l >= 0)
        st[sp] = t[q].l, sl[sp++] = lv + 1, st[sp] = t[q].r, sl[sp++] = lv + 1;
      else
        depth[t[q].r] = (u8)(lv < 255 ? lv : 255), mx = lv > mx ? lv : mx;
    }
    if (mx <= 16) break;
  }
  int p = 0;
  for (int l = 1; l <= 16; l++) {
    int b = 0;
    for (int s = 0; s < 256; s++)
      if (depth[s] == l) out[16 + p++] = (u8)s, b++;
    out[l - 1] = (u8)b;
  }
  return p;
}
// what stands in the blob for such a table until the decompressor can make
// it (coro.inc): n symbols 0..n-1, each with an 8-bit code (n = 256: two of
// them 9 bits), a table the parser accepts
static void jstd_placeholder(int n, u8* out) {
  for (int l = 0; l < 16; l++) out[l] = 0;
  out[7] = (u8)(n < 256 ? n : 254);
  out[8] = (u8)(n < 256 ? 0 : 2);
  for (int s = 0; s < n; s++) out[16 + s] = (u8)s;
}
