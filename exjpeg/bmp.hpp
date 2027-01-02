// exjpeg - BMP parsing which keeps everything needed to restore the file byte by byte
#pragma once
#include "common.hpp"

struct Bmp {
  int W = 0, H = 0, bpp = 0;
  bool topdown = false;
  Bytes prefix, suffix; // all bytes before/after the pixel rows
  Bytes pad;            // row padding, empty when all-zero
  Bytes alpha;          // 4th byte of 32-bit pixels
  Bytes px;
  int nc = 0; // top-down samples, RGB order or 8-bit gray/index
  size_t stride() const { return (size_t(W) * bpp / 8 + 3) & ~size_t(3); }

  static int g16(const byte *p) { return p[0] | p[1] << 8; }
  static u32 g32(const byte *p) { return u32(p[0]) | u32(p[1]) << 8 | u32(p[2]) << 16 | u32(p[3]) << 24; }
  static void p16(byte *p, u32 v) {
    p[0] = byte(v);
    p[1] = byte(v >> 8);
  }
  static void p32(byte *p, u32 v) {
    p16(p, v);
    p16(p + 2, v >> 16);
  }

  // most likely header for the given geometry; used as a predictor only
  Bytes default_prefix(size_t len, size_t total) const {
    Bytes h(std::max<size_t>(len, 54), 0);
    h[0] = 'B';
    h[1] = 'M';
    p32(&h[2], u32(total));
    p32(&h[10], u32(len));
    p32(&h[14], 40);
    p32(&h[18], u32(W));
    p32(&h[22], u32(topdown ? -H : H));
    p16(&h[26], 1);
    p16(&h[28], u32(bpp));
    p32(&h[34], u32(stride() * H));
    if(bpp == 8)
      for(size_t i = 54; i < h.size(); i++)
        h[i] = (i - 54) % 4 < 3 ? byte((i - 54) / 4) : 0;
    h.resize(len);
    return h;
  }
  size_t total() const { return prefix.size() + stride() * H + suffix.size(); }

  void parse(const Bytes &f) {
    size_t n = f.size();
    if(n < 54 || f[0] != 'B' || f[1] != 'M')
      fail("input is not a BMP file");
    u32 off = g32(&f[10]), hs = g32(&f[14]);
    if(hs < 40 || hs > n)
      fail("unsupported BMP header type");
    int w = int(g32(&f[18])), h = int(g32(&f[22]));
    bpp = g16(&f[28]);
    u32 comp = g32(&f[30]);
    if(bpp != 8 && bpp != 24 && bpp != 32)
      fail("unsupported BMP: only 8, 24 and 32 bits per pixel are handled");
    if(comp == 3 && bpp == 32) {
      if(n < 66 || g32(&f[54]) != 0xFF0000u || g32(&f[58]) != 0xFF00u || g32(&f[62]) != 0xFFu)
        fail("unsupported BMP: non-BGRA bit masks");
    } else if(comp != 0)
      fail("unsupported BMP: compressed pixel data");
    topdown = h < 0;
    if(h == INT32_MIN)
      fail("bad BMP size");
    if(topdown)
      h = -h;
    if(w <= 0 || h <= 0 || w > 65500 || h > 65500)
      fail("BMP dimensions do not fit into a JPEG");
    W = w;
    H = h;
    size_t st = stride();
    if(off < 14 + hs || off > n || (n - off) / st < size_t(H))
      fail("truncated BMP file");
    prefix.assign(f.begin(), f.begin() + off);
    suffix.assign(f.begin() + off + st * H, f.end());
    nc = bpp == 8 ? 1 : 3;
    px.resize(size_t(W) * H * nc);
    int bp = bpp / 8;
    size_t pw = st - size_t(W) * bp;
    bool nz = false;
    pad.resize(pw * H);
    if(bpp == 32)
      alpha.resize(size_t(W) * H);
    for(int y = 0; y < H; y++) {
      const byte *s = &f[off + st * (topdown ? y : H - 1 - y)];
      byte *d = &px[size_t(y) * W * nc];
      if(nc == 1)
        memcpy(d, s, W);
      else
        for(int x = 0; x < W; x++) {
          d[x * 3] = s[x * bp + 2];
          d[x * 3 + 1] = s[x * bp + 1];
          d[x * 3 + 2] = s[x * bp];
          if(bp == 4)
            alpha[size_t(y) * W + x] = s[x * 4 + 3];
        }
      for(size_t i = 0; i < pw; i++)
        nz |= (pad[y * pw + i] = s[size_t(W) * bp + i]) != 0;
    }
    if(!nz)
      pad.clear();
  }

  Bytes build() const {
    size_t st = stride(), pw = st - size_t(W) * bpp / 8;
    int bp = bpp / 8;
    Bytes f(total(), 0);
    memcpy(f.data(), prefix.data(), prefix.size());
    for(int y = 0; y < H; y++) {
      byte *d = &f[prefix.size() + st * (topdown ? y : H - 1 - y)];
      const byte *s = &px[size_t(y) * W * nc];
      if(nc == 1)
        memcpy(d, s, W);
      else
        for(int x = 0; x < W; x++) {
          d[x * bp + 2] = s[x * 3];
          d[x * bp + 1] = s[x * 3 + 1];
          d[x * bp] = s[x * 3 + 2];
          if(bp == 4)
            d[x * 4 + 3] = alpha[size_t(y) * W + x];
        }
      if(!pad.empty())
        memcpy(d + size_t(W) * bp, &pad[y * pw], pw);
    }
    if(!suffix.empty())
      memcpy(&f[prefix.size() + st * H], suffix.data(), suffix.size());
    return f;
  }
};
