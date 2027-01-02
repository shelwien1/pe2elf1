// exjpeg - BMP layout: the samples are only a part of the file, the rest has to be restored byte by byte as well

struct Bmp {
  int W = 0, H = 0, bpp = 0;
  int nc = 0; // components: 3, or 1 for 8-bit gray/index
  bool topdown = false;
  size_t pre = 0, suf = 0; // number of bytes before/after the pixel rows
  byte *f = nullptr;       // the file
  size_t used() const { return size_t(W) * bpp / 8; }
  size_t stride() const { return (used() + 3) & ~size_t(3); }
  size_t total() const { return pre + stride() * H + suf; }
  byte *row(int y) const { return f + pre + stride() * (topdown ? y : H - 1 - y); } // from top to bottom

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

  // most likely header for the given geometry, 54 bytes; used as a predictor only
  void header(byte *h) const {
    memset(h, 0, 54);
    h[0] = 'B';
    h[1] = 'M';
    p32(h + 2, u32(total()));
    p32(h + 10, u32(pre));
    p32(h + 14, 40);
    p32(h + 18, u32(W));
    p32(h + 22, u32(topdown ? -H : H));
    p16(h + 26, 1);
    p16(h + 28, u32(bpp));
    p32(h + 34, u32(stride() * H));
  }

  void parse(byte *file, size_t n) {
    f = file;
    if(n < 54 || f[0] != 'B' || f[1] != 'M')
      fail("input is not a BMP file");
    u32 off = g32(f + 10), hs = g32(f + 14);
    if(hs < 40 || hs > n)
      fail("unsupported BMP header type");
    int w = int(g32(f + 18)), h = int(g32(f + 22));
    bpp = g16(f + 28);
    u32 comp = g32(f + 30);
    if(bpp != 8 && bpp != 24 && bpp != 32)
      fail("unsupported BMP: only 8, 24 and 32 bits per pixel are handled");
    if(comp == 3 && bpp == 32) {
      if(n < 66 || g32(f + 54) != 0xFF0000u || g32(f + 58) != 0xFF00u || g32(f + 62) != 0xFFu)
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
    nc = bpp == 8 ? 1 : 3;
    size_t st = stride();
    if(off < 14 + hs || off > n || (n - off) / st < size_t(H))
      fail("truncated BMP file");
    pre = off;
    suf = n - off - st * H;
  }

  // R=G=B in all pixels?
  bool gray() const {
    const int bp = bpp / 8;
    if(nc == 1)
      return false;
    for(int y = 0; y < H; y++) {
      const byte *s = row(y);
      for(int x = 0; x < W; x++, s += bp)
        if(s[0] != s[1] || s[0] != s[2])
          return false;
    }
    return true;
  }
  bool padded() const { // is there any nonzero row padding?
    const size_t a = used(), b = stride();
    for(int y = 0; y < H; y++)
      for(size_t i = a; i < b; i++)
        if(row(y)[i])
          return true;
    return false;
  }
  bool flat_alpha() const { // is the 4th byte of all 32-bit pixels the same?
    for(int y = 0; y < H; y++)
      for(int x = 0; x < W; x++)
        if(row(y)[x * 4 + 3] != row(0)[3])
          return false;
    return true;
  }

  // samples px: from top to bottom, RGB order, n of them per pixel; n=1: gray
  void get(byte *px, int n) const {
    const int bp = bpp / 8;
    for(int y = 0; y < H; y++) {
      const byte *s = row(y);
      for(int x = 0; x < W; x++, s += bp, px += n)
        if(n == 1)
          px[0] = s[0];
        else
          px[0] = s[2], px[1] = s[1], px[2] = s[0];
    }
  }
  void put(const byte *px, int n) const {
    const int bp = bpp / 8;
    for(int y = 0; y < H; y++) {
      byte *d = row(y);
      for(int x = 0; x < W; x++, d += bp, px += n)
        if(bp == 1)
          d[0] = px[0];
        else
          d[2] = px[0], d[1] = px[n / 2], d[0] = px[n - 1];
    }
  }
};
