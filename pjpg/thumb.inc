// thumb.inc -- pjpg c's -thumb: a small JPEG picture of the input's first
// images, beside the archive (which it does not change). (Included by
// pjpg.inc, inside namespace pj, after coro.inc.)
//
// thumb_make() walks the input as it is for the JPEG images in it (in text
// too: PjStarts), as many as there are tiles: the images nested in another's
// segments are passed over with it (pj_image_end()), and so are those its MPF
// index lists (a camera's preview, an HDR gain map) and an image that is
// another's smaller copy (a raw file's preview: th_copy()). Each is reduced
// into its tile's box, upright (its EXIF orientation), its shape kept and
// never enlarged: from a thumbnail it holds, where one has the size wanted,
// else from its coefficients, of which the parser fills the planes as for
// the codec and the reduced inverse DCT takes 1, 4, 16 or 64 a block, then a
// cubic filter, and its luma sharpened. One image makes a picture of its own
// size (its thumbnail's bytes as they are, where that is it), more of them a
// sheet of tiles. Integers only; the same picture whatever the threads.

// (the size: what the samples' own mostly are; the quality, with 4:4:4: 75
// and 4:2:0, theirs, lost more than the reduction: PLAN.md section 16)
enum { kThumbW = 160, kThumbH = 120, kThumbQ = 90 };

struct ThumbOpt {
  const char* fn;  // (null: none)
  int w, h;        // an image's box
  int nx, ny;      // the sheet's tiles
};
// "FILE[:WxH[,CxR]]" into o, its name into name (room bytes): false where
// what follows the last ':' starts as sizes do and is none. (A name may
// hold others, and a drive's)
static bool thumb_opt(const char* s, ThumbOpt& o, char* name, size_t room) {
  o.w = kThumbW, o.h = kThumbH, o.nx = o.ny = 1;
  size_t n = strlen(s);
  const char* c = strrchr(s, ':');
  if (c && c[1] && !c[1 + strspn(c + 1, "0123456789xX,")]) {
    n = (size_t)(c - s);
    auto num = [&](int& v) {
      if (*c < '0' || *c > '9') return false;
      for (v = 0; *c >= '0' && *c <= '9'; c++) v = Min(v * 10 + (*c - '0'), 1 << 20);
      return v > 0;
    };
    auto two = [&](int& a, int& b) { return num(a) && (*c | 32) == 'x' && (c++, num(b)); };
    c++;
    if (*c != ',' && !two(o.w, o.h)) return false;
    if (*c == ',' && (c++, !two(o.nx, o.ny))) return false;
    if (*c) return false;
  }
  if (!n || n >= room) return false;
  memcpy(name, s, n), name[n] = 0;
  o.fn = name;
  // (a JPEG image's sides, and 2^28 pixels)
  const i64 x = (i64)o.w * o.nx, y = (i64)o.h * o.ny;
  return x <= 65535 && y <= 65535 && x * y <= (i64)1 << 28;
}

// cos(k pi / 16) in 2^-14ths
static int th_cos(int k) {
  static const int t[9] = {16384, 16069, 15137, 13623, 11585, 9102, 6270, 3196, 0};
  k &= 31;
  if (k > 16) k = 32 - k;
  return k > 8 ? -t[16 - k] : t[k];
}
// the DCT's matrix at a size of N (1, 2, 4, 8): the term of coefficient u
// at sample x, in 2^-15ths (C(u) / 2 cos((2x + 1) u pi / 2N))
static void th_dct(int N, int m[8][8]) {
  for (int u = 0; u < N; u++)
    for (int x = 0; x < N; x++) m[u][x] = u ? th_cos((2 * x + 1) * u * (8 / N)) : th_cos(4);
}

// a TIFF block's (EXIF's, MPF's) numbers, 0 past its end
struct ThTiff {
  const u8* t;
  size_t n;
  bool le;
  bool Init(const u8* p, size_t k) {
    t = p, n = k;
    if (n < 8) return false;
    le = t[0] == 'I';
    return (t[0] == 'I' || t[0] == 'M') && t[0] == t[1] && u16at(2) == 42;
  }
  u32 u16at(size_t o) const { return o + 2 > n ? 0 : le ? (u32)t[o] | (u32)t[o + 1] << 8 : (u32)t[o] << 8 | t[o + 1]; }
  u32 u32at(size_t o) const { return le ? u16at(o) | u16at(o + 2) << 16 : u16at(o) << 16 | u16at(o + 2); }
  // where its first directory's entry of a tag is (0: it has none)
  size_t find(u32 tag) const {
    const size_t d = u32at(4), ne = u16at(d);
    for (size_t e = 0; e < ne && d + 2 + 12 * e + 12 <= n; e++)
      if (u16at(d + 2 + 12 * e) == tag) return d + 2 + 12 * e;
    return 0;
  }
};

// what a picture of the image of the n bytes at p needs of its segments
struct ThHead {
  int sof, w, h, nc, orient, adobe;  // (sof: the frame's marker; adobe: its APP14's transform, -1 none)
  bool jfif, dht;
  int id[4], tq[4];
  bool qs[4];      // (each component's table known, as its first scan found it)
  u16 q[4][64];    // (natural order)
  size_t hdr;      // where its first scan's segment starts
  size_t mpf, mn;  // the TIFF block of its MPF segment (0: none), and its bytes
};
// into h: false for one with no DCT frame or tables
static bool th_head(const u8* p, size_t n, ThHead& h) {
  memset(&h, 0, sizeof h);
  h.orient = 1, h.adobe = -1;
  u16 qt[4][64];
  bool qd[4] = {}, data = false, ok = false;
  for (size_t j = 2;;) {
    const u8* f = j < n ? (const u8*)memchr(p + j, 0xFF, n - j) : nullptr;
    if (!f || (j = (size_t)(f - p)) + 1 >= n) break;
    const u8 m = p[j + 1];
    if (m == 0xFF || m < 0xC0 || (m >= 0xD0 && m <= 0xD8)) {
      j += m == 0xFF ? 1 : 2;
      continue;
    }
    if (m == 0xD9 || j + 4 > n) break;
    const size_t L = (size_t)p[j + 2] << 8 | p[j + 3];
    if (L < 2 || j + 2 + L > n) break;
    const u8* s = p + j + 4;
    const size_t k = L - 2;
    data = data || m == 0xDA;
    if (m == 0xDB) {
      for (size_t i = 0; i < k;) {
        const int w16 = s[i] >> 4, t = s[i] & 15;
        i++;
        if (w16 > 1 || t > 3 || i + 64 * (size_t)(1 + w16) > k) break;
        for (int z = 0; z < 64; z++, i += 1 + w16) qt[t][jpeg_natural_order[z]] = w16 ? (u16)(s[i] << 8 | s[i + 1]) : s[i];
        qd[t] = true;
      }
    } else if (m == 0xC4)
      h.dht = true;
    else if (m == 0xDC && k >= 2 && !h.h)
      h.h = s[0] << 8 | s[1];
    else if ((m >= 0xC0 && m <= 0xCF && m != 0xC8 && m != 0xCC) || m == 0xF7 || m == 0xDE) {
      if (h.sof || (m > 0xC2 && m != 0xC9 && m != 0xCA) || k < 6 || s[5] < 1 || s[5] > 4 || k < 6 + 3 * (size_t)s[5]) return false;
      h.sof = m, h.h = s[1] << 8 | s[2], h.w = s[3] << 8 | s[4], h.nc = s[5];
      for (int c = 0; c < h.nc; c++) h.id[c] = s[6 + 3 * c], h.tq[c] = s[8 + 3 * c] & 3;
    } else if (m == 0xDA) {
      if (!h.hdr) h.hdr = j;
      for (size_t i = 0; k && i < s[0] && 2 + 2 * i < k; i++)
        for (int c = 0; c < h.nc; c++)
          if (h.id[c] == s[1 + 2 * i] && !h.qs[c] && qd[h.tq[c]]) memcpy(h.q[c], qt[h.tq[c]], sizeof h.q[c]), h.qs[c] = true;
    } else if (m == 0xE0 && k >= 5 && !memcmp(s, "JFIF", 5))
      h.jfif = true;
    else if (m == 0xEE && k >= 12 && !memcmp(s, "Adobe", 5))
      h.adobe = s[11];
    else if (!data && m == 0xE1 && k >= 6 && !memcmp(s, "Exif\0", 6)) {
      ThTiff t;
      const size_t e = t.Init(s + 6, k - 6) ? t.find(0x112) : 0;
      if (e && t.u16at(e + 2) == 3 && t.u16at(e + 8) >= 1 && t.u16at(e + 8) <= 8) h.orient = (int)t.u16at(e + 8);
    } else if (!data && m == 0xE2 && k >= 4 && !memcmp(s, "MPF", 4))
      h.mpf = j + 8, h.mn = k - 4;
    j += 2 + L;
  }
  ok = h.sof && h.w && h.h && h.hdr;
  for (int c = 0; c < h.nc; c++) ok = ok && h.qs[c];
  return ok;
}
// the images an image's MPF index lists: the i-th one's place from the
// image's start on (0: the image itself, or past the last), its type (1: a
// preview) in ty
static size_t th_mpf(const u8* p, const ThHead& h, size_t i, u32& ty) {
  ThTiff t;
  ty = 0;
  if (!h.mpf || !t.Init(p + h.mpf, h.mn)) return 0;
  const size_t e = t.find(0xB002);
  if (!e || 16 * i + 16 > t.u32at(e + 4)) return 0;
  const size_t o = t.u32at(e + 8) + 16 * i, at = t.u32at(o + 8);
  ty = t.u32at(o) >> 16 & 255;
  return at ? h.mpf + at : 0;
}

// the picture (sn samples a row, in a step of 1, nr rows, of which it
// covers the first SW by SH 2^-16ths) averaged over w by h equal boxes, into
// d a step of ds apart
static void th_area(const u8* s, size_t sn, size_t nr, u64 SW, u64 SH, int w, int h, u8* d, int ds) {
  Buf<u32> t;
  t.Init(), t.resize((size_t)w * nr);
  auto box = [](u64 S, int n, int i, size_t lim, u64& a, u64& b, size_t& i0, size_t& i1) {
    a = S * (u64)i / (u64)n, b = Max(S * ((u64)i + 1) / (u64)n, a + 1);
    i0 = Min((size_t)(a >> 16), lim - 1), i1 = Max(i0, Min((size_t)((b - 1) >> 16), lim - 1));
  };
  // (the part of sample k that lies in a..b, the last one's to b)
  auto part = [](u64 a, u64 b, size_t k, size_t i0, size_t i1) {
    return (k == i1 ? b : ((u64)k + 1) << 16) - (k == i0 ? a : (u64)k << 16);
  };
  u64 a, b;
  size_t i0, i1;
  for (int x = 0; x < w; x++) {
    box(SW, w, x, sn, a, b, i0, i1);
    for (size_t y = 0; y < nr; y++) {
      u64 v = 0;
      for (size_t k = i0; k <= i1; k++) v += part(a, b, k, i0, i1) * s[y * sn + k];
      t[y * (size_t)w + (size_t)x] = (u32)((v * 256 + (b - a) / 2) / (b - a));
    }
  }
  for (int y = 0; y < h; y++) {
    box(SH, h, y, nr, a, b, i0, i1);
    for (int x = 0; x < w; x++) {
      u64 v = 0;
      for (size_t k = i0; k <= i1; k++) v += part(a, b, k, i0, i1) * t[k * (size_t)w + (size_t)x];
      d[((size_t)y * (size_t)w + (size_t)x) * (size_t)ds] = (u8)Min<u64>(255, (v + (b - a) * 128) / ((b - a) * 256));
    }
  }
  t.Quit();
}

// the same picture by a cubic filter (Keys', a = -1/2: 1 at 0, 0 at 1 and
// past 2, below 0 between), as wide as a pixel of d where that is more than
// a sample, else interpolating; the samples past the edge left out
static void th_cubic(const u8* s, size_t sn, size_t nr, u64 SW, u64 SH, int w, int h, u8* d, int ds) {
  const size_t row = sn;
  sn = Min(sn, (size_t)((SW + 65535) >> 16)), nr = Min(nr, (size_t)((SH + 65535) >> 16));
  Buf<int> t, k;
  t.Init(), t.resize((size_t)w * nr), k.Init();
  // (pixel i of n: its samples' weights into k, the first one's place in i0; their sum)
  auto taps = [&](u64 S, int n, int i, size_t lim, size_t& i0) {
    const u64 st = Max<u64>(65536, S / (u64)n), c = Min(S * (2 * (u64)i + 1) / (2 * (u64)n), ((u64)lim << 16) - 1);
    i0 = c > 2 * st ? (size_t)((c - 2 * st) >> 16) : 0;
    k.clear();
    i64 sum = 0;
    for (size_t j = i0; j < lim && ((u64)j << 16) < c + 2 * st; j++) {
      const u64 a = ((u64)j << 16) + 32768;
      const i64 u = (i64)(((a > c ? a - c : c - a) << 14) / st), u2 = u * u >> 14, u3 = u2 * u >> 14;
      const i64 v = u < 16384 ? (3 * u3 - 5 * u2 + 32768) >> 1 : u < 32768 ? (5 * u2 - u3 - 8 * u + 65536) >> 1 : 0;
      k.push_back((int)v), sum += v;
    }
    return sum;
  };
  size_t i0;
  for (int x = 0; x < w; x++) {
    const i64 sum = taps(SW, w, x, sn, i0);
    for (size_t y = 0; y < nr; y++) {
      const u8* p = s + y * row + i0;
      i64 v = 0;
      for (size_t j = 0; j < k.size(); j++) v += (i64)k[j] * p[j];
      t[y * (size_t)w + (size_t)x] = (int)((v * 256 + sum / 2) / sum);  // (in 2^-8ths)
    }
  }
  Buf<i64> a;
  a.Init(), a.resize((size_t)w);
  for (int y = 0; y < h; y++) {
    const i64 sum = taps(SH, h, y, nr, i0) * 256;
    memset(a.p, 0, (size_t)w * sizeof(i64));
    for (size_t j = 0; j < k.size(); j++) {
      const int* p = t.p + (i0 + j) * (size_t)w;
      for (int x = 0; x < w; x++) a[(size_t)x] += (i64)k[j] * p[x];
    }
    for (int x = 0; x < w; x++) {
      const i64 v = (a[(size_t)x] + sum / 2) / sum;
      d[((size_t)y * (size_t)w + (size_t)x) * (size_t)ds] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
  }
  a.Quit(), t.Quit(), k.Quit();
}

// the luma of the w by h pixels at px sharpened: g 16ths of what it differs
// by from its mean over 3 by 3 (1 2 1 each way) added to it
static void th_sharpen(u8* px, int w, int h, int g) {
  Buf<u8> l;
  l.Init(), l.resize((size_t)w * (size_t)h);
  for (size_t i = 0; i < l.size(); i++) l[i] = px[3 * i];
  for (int y = 0; y < h; y++) {
    const u8 *b = l.p + (size_t)y * (size_t)w, *a = y ? b - w : b, *c = y + 1 < h ? b + w : b;
    for (int x = 0; x < w; x++) {
      const int i = x ? x - 1 : x, j = x + 1 < w ? x + 1 : x;
      const int m = a[i] + 2 * a[x] + a[j] + 2 * (b[i] + 2 * b[x] + b[j]) + c[i] + 2 * c[x] + c[j];
      const int v = (256 * b[x] + g * (16 * b[x] - m) + 128) >> 8;
      px[3 * ((size_t)y * (size_t)w + (size_t)x)] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
  }
  l.Quit();
}

// component c of the image jp has parsed, reduced to w by h samples, into d
// a step of 3 apart: each block's samples by the inverse DCT at the
// smallest size that leaves twice as many as wanted or more, then filtered
static void th_plane(const pjpg& jp, int c, const u16* q, int w, int h, u8* d) {
  const u64 hs = (u64)jp.comp_info[c].h_samp_factor, vs = (u64)jp.comp_info[c].v_samp_factor;
  const u64 hm = (u64)jp.max_h_samp_factor * 8, vm = (u64)jp.max_v_samp_factor * 8, iw = jp.image_width, ih = jp.image_height;
  int N = 1;
  while (N < 8 && (iw * hs * (u64)N < 2 * (u64)w * hm || ih * vs * (u64)N < 2 * (u64)h * vm)) N *= 2;
  const u64 SW = Max<u64>(1, (iw * hs * (u64)N << 16) / hm), SH = Max<u64>(1, (ih * vs * (u64)N << 16) / vm);
  const size_t bw = Min((size_t)jp.cpw[c], (size_t)((SW + ((u64)N << 16) - 1) / ((u64)N << 16)));
  const size_t bh = Min((size_t)jp.cph[c], (size_t)((SH + ((u64)N << 16) - 1) / ((u64)N << 16)));
  const size_t sn = bw * (size_t)N;
  Buf<u8> s;
  s.Init(), s.resize(sn * bh * (size_t)N);
  int m[8][8];
  th_dct(N, m);
  const int sh = jp.data_precision - 8;
  // (1/2, and 1/32 for a half that the cosines' rounding left just short: up, as libjpeg's)
  const i64 r = (i64)17 << (15 + sh);
  for (size_t by = 0; by < bh; by++)
    for (size_t bx = 0; bx < bw; bx++) {
      const short* f = jp.cpl[c] + (by * jp.cpw[c] + bx) * 64;
      u8* o = s.p + (by * sn + bx) * (size_t)N;
      i64 t[8][8];
      for (int v = 0; v < N; v++)
        for (int x = 0; x < N; x++) {
          i64 a = 0;
          for (int u = 0; u < N; u++) a += (i64)f[8 * v + u] * q[8 * v + u] * m[u][x];
          t[v][x] = (a + 512) >> 10;
        }
      for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
          i64 a = 0;
          for (int v = 0; v < N; v++) a += t[v][x] * m[v][y];
          a = ((a + r) >> (20 + sh)) + 128;
          o[(size_t)y * sn + (size_t)x] = (u8)(a < 0 ? 0 : a > 255 ? 255 : a);
        }
    }
  th_cubic(s.p, sn, bh * (size_t)N, SW, SH, w, h, d, 3);
  s.Quit();
}

static u8 th_u8(int v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }
static void th_rgb(u8* p) {  // YCbCr to RGB, in place
  const int y = p[0], b = p[1] - 128, r = p[2] - 128;
  p[0] = th_u8(y + ((91881 * r + 32768) >> 16)), p[1] = th_u8(y + ((-22554 * b - 46802 * r + 32768) >> 16));
  p[2] = th_u8(y + ((116130 * b + 32768) >> 16));
}
static void th_ycc(u8* p) {  // and back
  const int r = p[0], g = p[1], b = p[2];
  p[0] = (u8)((19595 * r + 38470 * g + 7471 * b + 32768) >> 16);
  p[1] = th_u8(((-11059 * r - 21709 * g + 32768 * b + 32768) >> 16) + 128);
  p[2] = th_u8(((32768 * r - 27439 * g - 5329 * b + 32768) >> 16) + 128);
}

// the image of the n bytes at p (its th_head() h) as w by h pixels, YCbCr,
// into memory of their own, returned: null where nothing of it decodes (one
// cut or damaged: what its data gives, the rest grey; with whole, null)
static u8* th_pixels(const u8* p, size_t n, const ThHead& h, int w, int ht, bool whole) {
  pjpg* jp = parser_new();
  parser_run(jp, p, n, kVersion);
  bool ok = jp->cpl[0] && jp->n_spans && jp->num_components == h.nc && !jp->sof_lossless && jp->image_width && jp->image_height &&
            (jp->data_precision == 8 || jp->data_precision == 12);
  if (whole)
    for (uint i = 0; ok && i < jp->n_spans; i++) ok = jp->spans[i].ok && !jp->spans[i].cut;
  if (ok && !jp->spans[0].ok) {
    ok = false;
    const size_t k = (size_t)jp->cpw[0] * jp->cph[0] * 64;
    for (size_t i = 0; i < k && !ok; i++) ok = jp->cpl[0][i] != 0;
  }
  u8* px = nullptr;
  if (ok) {
    const size_t k = (size_t)w * (size_t)ht;
    px = (u8*)mem_alloc(3 * k);
    memset(px, 128, 3 * k);
    // (the colours as libjpeg takes them: JFIF's, APP14's, the components' names')
    const bool rgb = h.nc == 3 && !h.jfif && (h.adobe >= 0 ? h.adobe == 0 : h.id[0] == 'R' && h.id[1] == 'G' && h.id[2] == 'B');
    for (int c = 0; c < (h.nc < 3 ? 1 : 3); c++) th_plane(*jp, c, h.q[c], w, ht, px + c);
    if (h.nc == 4) {  // CMYK, or YCCK; with an APP14 of Adobe's its values turned over
      Buf<u8> kp;
      kp.Init(), kp.resize(3 * k);
      th_plane(*jp, 3, h.q[3], w, ht, kp.p);
      for (size_t i = 0; i < k; i++) {
        u8* v = px + 3 * i;
        if (h.adobe == 2) th_rgb(v), v[0] = 255 - v[0], v[1] = 255 - v[1], v[2] = 255 - v[2];
        for (int c = 0; c < 3; c++) v[c] = (u8)(h.adobe >= 0 ? (v[c] * kp[3 * i] + 127) / 255 : ((255 - v[c]) * (255 - kp[3 * i]) + 127) / 255);
        th_ycc(v);
      }
      kp.Quit();
    } else if (rgb)
      for (size_t i = 0; i < k; i++) th_ycc(px + 3 * i);
  }
  parser_free(jp);
  return px;
}

// px (w by h, YCbCr) turned upright from the EXIF orientation o it is
// stored in; w and h then its own
static void th_turn(u8*& px, int& w, int& h, int o) {
  if (o == 1) return;
  u8* d = (u8*)mem_alloc(3 * (size_t)w * (size_t)h);
  const int W = o >= 5 ? h : w, H = o >= 5 ? w : h;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      int a = o >= 5 ? y : x, b = o >= 5 ? x : y;  // (where it is stored)
      if (o == 2 || o == 3 || o == 7 || o == 8) a = w - 1 - a;
      if (o == 3 || o == 4 || o == 6 || o == 7) b = h - 1 - b;
      memcpy(d + 3 * ((size_t)y * (size_t)W + (size_t)x), px + 3 * ((size_t)b * (size_t)w + (size_t)a), 3);
    }
  mem_free(px), px = d;
  w = W, h = H;
}

// an image found, and its tile
struct ThTile {
  const u8* p;    // its bytes, n of them, and the av there are from its start to the input's end
  size_t n, av;
  u8* own;        // (them, where they are a copy: decoded from text, or the input's read by windows; else null)
  ThHead hd;
  bool ok, grey, held;  // (held: from a thumbnail the image holds)
  int iw, ih;     // the image's size, upright
  int w, h;       // the tile's
  u8* px;         // the tile (YCbCr)
  const u8* tp;   // the thumbnail it is, where it is one's bytes as they are (else null)
  size_t tn;
  u8 sg[1024];    // its luma as 32 by 32 (th_copy())
  void Quit() { mem_free(own), mem_free(px); }
};
template <class P>
struct Thumb {
  const PjSrc* s;
  P in;
  u64 n, at;      // the input, and how far it is walked
  ThumbOpt o;
  PjStartsOf<P> st;
  Buf<ThTile> c, t;  // the images found last, those taken
  Buf<u64> skip;  // where the images start that the MPF index of the last one lists

  // an image of w by h pixels in the box
  void fit(int w, int h, int& x, int& y) const {
    if (w <= o.w && h <= o.h)
      x = w, y = h;
    else if ((i64)w * o.h >= (i64)h * o.w)
      x = o.w, y = Max(1, (int)(((i64)h * o.w + w / 2) / w));
    else
      y = o.h, x = Max(1, (int)(((i64)w * o.h + h / 2) / h));
  }
  // the image at p (n bytes there from it on) one more found, from text or
  // not; returns its end
  size_t found(const u8* p, size_t k, bool text) {
    const size_t e = (size_t)pj_image_end(p, k, 0);
    ThTile x;
    memset(&x, 0, sizeof x);
    if (!th_head(p, e, x.hd)) return e;
    if (text) memcpy(x.own = (u8*)mem_alloc(e), p, e);
    x.p = text ? x.own : p, x.n = e, x.av = text ? e : k;
    c.push_back(x);
    return e;
  }
  // the same of the image at a in the input
  u64 found(const u8* p, u64 a) { return a + found(p + a, (size_t)(n - a), false); }
  // (read by windows: its bytes copied, those after it too that the
  // previews of its MPF index take, 64 MB of them at most; none of more
  // than 256 MB)
  u64 found(PjAt& p, u64 a) {
    const u64 e = pj_image_end(p, n, a);
    if (e - a > (u64)256 << 20) return e;
    auto get = [&](u64 k) {
      u8* const b = (u8*)mem_alloc((size_t)k);
      u8* q = b;
      s->each(a, k, [&](const u8* f, size_t l) { memcpy(q, f, l), q += l; });
      return b;
    };
    ThTile x;
    memset(&x, 0, sizeof x);
    x.own = get(e - a);
    if (!th_head(x.own, (size_t)(e - a), x.hd)) {
      mem_free(x.own);
      return e;
    }
    u64 z = e - a;
    u32 ty;
    for (size_t i = 0; i < 64; i++)
      if (const size_t d = th_mpf(x.own, x.hd, i, ty))
        if (ty == 1 && a + d + 3 < n && p[a + d] == 0xFF && p[a + d + 1] == 0xD8)
          if (const u64 y = pj_image_end(p, n, a + d); y - e <= (u64)64 << 20 && y > a + z) z = y - a;
    if (z > e - a) mem_free(x.own), x.own = get(z);
    x.p = x.own, x.n = (size_t)(e - a), x.av = (size_t)z;
    c.push_back(x);
    return e;
  }
  // the text at a decoded into b (pj_text_dec()), 64 MB of it at most
  u64 text(const u8* p, u64 a, Buf<u8>& b) { return pj_text_dec(p, (size_t)n, (size_t)a, (size_t)1 << 26, b); }
  u64 text(PjAt& p, u64 a, Buf<u8>& b) {
    const u64 f = a ? a - 1 : 0, k = Min(Min(n, pj_text_end(p, n, a) + 64) - f, (u64)128 << 20);
    Buf<u8> t;
    t.Init();
    const u8* const q = s->view(f, (size_t)k, t);
    const u64 e = pj_text_dec(q, (size_t)k, (size_t)(a - f), (size_t)1 << 26, b);
    t.Quit();
    return e ? f + e : 0;
  }
  // the next images found, until there are k or the input ends
  void walk(size_t k) {
    Buf<u8> b;
    b.Init();
    while (at < n && c.size() < k) {
      if (!pj_starts_at(in, n, at) && (at = st.next(at, n)) >= n) break;
      if (in[at] != 0xFF) {  // text
        const u64 e = text(in, at, b);
        for (size_t i = 0; i + 2 < b.size();) {
          const u8* q = (const u8*)memchr(b.p + i, 0xFF, b.size() - 2 - i);
          if (!q) break;
          i = (size_t)(q - b.p);
          i = q[1] == 0xD8 && q[2] == 0xFF ? i + Max((size_t)3, found(q, b.size() - i, true)) : i + 1;
        }
        at = Max(e, at + 1);
        continue;
      }
      bool listed = false;
      for (const u64 s : skip) listed = listed || s == at;
      if (listed) {
        at = Max((u64)pj_image_end(in, n, at), at + 3);
        continue;
      }
      const u64 a = at;
      const size_t was = c.size();
      at = Max(a + 3, found(in, a));
      if (c.size() == was || !c[was].hd.mpf) continue;
      skip.clear();
      u32 ty;
      for (size_t i = 0; i < 64; i++)
        if (const size_t s = th_mpf(c[was].p, c[was].hd, i, ty)) skip.push_back(a + s);
    }
    b.Quit();
  }
  // tile x made: from a thumbnail its image holds, of the size wanted, else
  // from the image
  void make(ThTile& x) const {
    const ThHead& h = x.hd;
    x.iw = h.orient >= 5 ? h.h : h.w, x.ih = h.orient >= 5 ? h.w : h.h;
    int fw, fh;
    fit(x.iw, x.ih, fw, fh);
    auto take = [&](size_t s, size_t lim) {  // (one at p[s], its segment's or the input's end at lim)
      u8 f[16];
      if (s + 4 > lim || x.p[s] != 0xFF || x.p[s + 1] != 0xD8 || !pj_frame_at(x.p, lim, s, f)) return false;
      int w = f[4] << 8 | f[5], ht = f[2] << 8 | f[3];
      const int uw = h.orient >= 5 ? ht : w, uh = h.orient >= 5 ? w : ht;
      if (uw > Min(o.w, x.iw) || uh > Min(o.h, x.ih)) return false;
      if ((uw != o.w || uh != o.h) && (uw < fw - 1 || uw > fw + 1 || uh < fh - 1 || uh > fh + 1)) return false;
      const size_t k = (size_t)pj_image_end(x.p, lim, s) - s;
      ThHead g;
      if (x.p[s + k - 2] != 0xFF || x.p[s + k - 1] != 0xD9 || !th_head(x.p + s, k, g) || g.w != w || g.h != ht) return false;
      if (!(x.px = th_pixels(x.p + s, k, g, w, ht, true))) return false;
      if (h.orient == 1 && g.dht && g.sof <= 0xC2 && g.nc != 4) x.tp = x.p + s, x.tn = k;
      x.held = true, x.w = w, x.h = ht, x.grey = g.nc < 3;
      return true;
    };
    // (its APPn segments', then its MPF index's previews)
    for (size_t j = 2; j + 4 <= h.hdr && !x.ok;) {
      if (x.p[j] != 0xFF || x.p[j + 1] < 0xC0 || x.p[j + 1] == 0xFF || (x.p[j + 1] >= 0xD0 && x.p[j + 1] <= 0xD8)) {
        j++;
        continue;
      }
      const size_t e = Min(h.hdr, j + 2 + Max((size_t)2, (size_t)x.p[j + 2] << 8 | x.p[j + 3]));
      if ((x.p[j + 1] & 0xF0) == 0xE0)
        for (size_t s = j + 4; s + 4 <= e && !x.ok; s++)
          if (x.p[s] == 0xFF && x.p[s + 1] == 0xD8 && x.p[s + 2] == 0xFF) x.ok = take(s, e);
      j = e;
    }
    u32 ty;
    for (size_t i = 0; i < 64 && !x.ok; i++)
      if (const size_t s = th_mpf(x.p, h, i, ty))
        if (ty == 1 && s < x.av) x.ok = take(s, x.av);
    if (!x.ok) {
      x.w = h.orient >= 5 ? fh : fw, x.h = h.orient >= 5 ? fw : fh, x.grey = h.nc < 3;
      x.px = th_pixels(x.p, x.n, h, x.w, x.h, false), x.ok = x.px != nullptr;
    }
    if (!x.ok) return;
    th_turn(x.px, x.w, x.h, h.orient);
    Buf<u8> l;
    l.Init(), l.resize((size_t)x.w * (size_t)x.h);
    for (size_t i = 0; i < l.size(); i++) l[i] = x.px[3 * i];
    th_area(l.p, (size_t)x.w, (size_t)x.h, (u64)x.w << 16, (u64)x.h << 16, 32, 32, x.sg, 1);
    l.Quit();
    // (made here and reduced: by half its difference where to half the size or less, less so above)
    if (const int g = x.held ? 0 : Min(8, 8 * Max(x.iw - x.w, x.ih - x.h) / (x.iw - x.w > x.ih - x.h ? x.w : x.h))) th_sharpen(x.px, x.w, x.h, g);
  }
  static void make_one(void* ctx, size_t i) { ((Thumb*)ctx)->make(((Thumb*)ctx)->c[i]); }
};
// whether a is b at half its size or less: the same shape, and their
// lumas' difference (as 32 by 32) a 32nd of its variance or less
static bool th_copy(const ThTile& a, const ThTile& b) {
  if (2 * a.iw > b.iw || 2 * a.ih > b.ih) return false;
  // (a's sides to a pixel or 1 % those of b reduced)
  const i64 d = (i64)a.iw * b.ih - (i64)a.ih * b.iw, lim = Max<i64>(Max(b.iw, b.ih), (i64)a.iw * b.ih / 100);
  if (d > lim || d < -lim) return false;
  i64 s = 0, ss = 0, e = 0;
  for (int i = 0; i < 1024; i++) s += b.sg[i], ss += b.sg[i] * b.sg[i], e += (a.sg[i] - b.sg[i]) * (a.sg[i] - b.sg[i]);
  return e * 32 * 1024 < ss * 1024 - s * s;
}

// a baseline JPEG image of the w by h pixels at px (YCbCr, 3 bytes each):
// 4:4:4, or grey, quality kThumbQ, its Huffman tables its own
struct ThEnc {
  Buf<u8> o;
  u64 acc;
  int nb;
  u32 f[4][256];             // (each table's symbols: DC and AC, luma then chroma)
  u16 code[4][256];
  u8 len[4][256];
  void seg(int m, size_t k) {  // a segment's marker and length, of k bytes
    const u8 b[4] = {0xFF, (u8)m, (u8)((k + 2) >> 8), (u8)(k + 2)};
    o.append(b, 4);
  }
  void put(u32 v, int k) {
    acc = acc << k | v, nb += k;
    while (nb >= 8) {
      nb -= 8;
      const u8 b = (u8)(acc >> nb);
      o.push_back(b);
      if (b == 0xFF) o.push_back(0);
    }
  }
  // a value's symbol of table t (run and size), then its bits
  void sym(int t, int run, int v, bool cnt) {
    const int a = v < 0 ? -v : v, k = a ? 32 - __builtin_clz((unsigned)a) : 0, s = run << 4 | k;
    if (cnt) {
      f[t][s]++;
      return;
    }
    put(code[t][s], len[t][s]);
    if (k) put((u32)(v < 0 ? v + (1 << k) - 1 : v), k);
  }
  void block(const short* z, int& dc, int c, bool cnt) {
    sym(2 * c, 0, z[0] - dc, cnt), dc = z[0];
    int run = 0;
    for (int k = 1; k < 64; k++) {
      if (!z[k]) {
        run++;
        continue;
      }
      for (; run > 15; run -= 16) sym(2 * c + 1, 15, 0, cnt);
      sym(2 * c + 1, run, z[k], cnt), run = 0;
    }
    if (run) sym(2 * c + 1, 0, 0, cnt);
  }
  void make(const u8* px, int w, int h, bool grey) {
    const int mx = (w + 7) / 8, my = (h + 7) / 8, nc = grey ? 1 : 3;
    u8 q[2][64];
    jstd_qtab(0, kThumbQ, q[0]), jstd_qtab(1, kThumbQ, q[1]);
    int m[8][8];
    th_dct(8, m);
    // the blocks' values, zigzag, in the scan's order
    Buf<short> z;
    z.Init(), z.resize((size_t)mx * (size_t)my * (size_t)nc * 64);
    short* d = z.p;
    for (int y = 0; y < my; y++)
      for (int x = 0; x < mx; x++)
        for (int c = 0; c < nc; c++, d += 64) {
          int s[8][8];
          i64 t[8][8];
          for (int i = 0; i < 8; i++)
            for (int j = 0; j < 8; j++)
              s[i][j] = px[3 * ((size_t)Min(8 * y + i, h - 1) * (size_t)w + (size_t)Min(8 * x + j, w - 1)) + (size_t)c] - 128;
          for (int i = 0; i < 8; i++)
            for (int u = 0; u < 8; u++) {
              i64 a = 0;
              for (int j = 0; j < 8; j++) a += s[i][j] * m[u][j];
              t[i][u] = a;
            }
          for (int k = 0; k < 64; k++) {
            const int n = (int)jpeg_natural_order[k], u = n & 7, v = n >> 3;
            i64 a = 0;
            for (int i = 0; i < 8; i++) a += t[i][u] * m[v][i];  // (in 2^-30ths)
            const i64 g = (i64)q[c > 0][k] << 30, r = ((a < 0 ? -a : a) + g / 2) / g;
            d[k] = (short)(a < 0 ? -r : r);
          }
        }
    static const u8 app0[14] = {'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0};
    const u8 soi[2] = {0xFF, 0xD8}, eoi[2] = {0xFF, 0xD9};
    o.append(soi, 2), seg(0xE0, 14), o.append(app0, 14);
    const int nt = grey ? 1 : 2;
    for (int t = 0; t < nt; t++) seg(0xDB, 65), o.push_back((u8)t), o.append(q[t], 64);
    seg(0xC0, 6 + 3 * (size_t)nc);
    const u8 sof[6] = {8, (u8)(h >> 8), (u8)h, (u8)(w >> 8), (u8)w, (u8)nc};
    o.append(sof, 6);
    for (int c = 0; c < nc; c++) o.push_back((u8)(c + 1)), o.push_back(0x11), o.push_back((u8)(c > 0));
    memset(f, 0, sizeof f), memset(len, 0, sizeof len);
    for (int pass = 0; pass < 2; pass++) {
      int dc[3] = {};
      d = z.p;
      for (size_t i = (size_t)mx * (size_t)my; i--;)
        for (int c = 0; c < nc; c++, d += 64) block(d, dc[c], c > 0, !pass);
      if (pass) break;
      for (int t = 0; t < 2 * nt; t++) {
        // (as many symbols as there are; none: counts no table of 16-bit codes fits)
        u8 b[16 + 256];
        const int ns = jstd_optimal(f[t], b);
        if (!ns) err_raise("no Huffman table for the thumbnail");
        seg(0xC4, 17 + (size_t)ns), o.push_back((u8)((t & 1) << 4 | t >> 1)), o.append(b, 16 + (size_t)ns);
        u32 cd = 0;
        for (int l = 1, k = 16; l <= 16; l++, cd <<= 1)
          for (int i = 0; i < b[l - 1]; i++, k++) code[t][b[k]] = (u16)cd++, len[t][b[k]] = (u8)l;
      }
      seg(0xDA, 4 + 2 * (size_t)nc), o.push_back((u8)nc);
      for (int c = 0; c < nc; c++) o.push_back((u8)(c + 1)), o.push_back(c ? 0x11 : 0);
      const u8 se[3] = {0, 63, 0};
      o.append(se, 3);
    }
    if (nb) put((1u << (8 - nb)) - 1, 8 - nb);
    o.append(eoi, 2);
    z.Quit();
  }
};

// what thumb_make() made
struct ThumbInfo {
  int w, h;           // the picture's size (0: no image found that decodes)
  size_t n, held;     // the images in it; of them, how many are the thumbnails images hold
};
// the picture of the images in the n bytes at p, by o, into out
template <class P>
static void thumb_of(const PjSrc& in, P p, u64 n, const ThumbOpt& o, Buf<u8>& out, ThumbInfo& r) {
  Thumb<P> u;
  u.s = &in, u.in = p, u.n = n, u.at = 0, u.o = o;
  u.st.Init(p, n), u.c.Init(), u.t.Init(), u.skip.Init();
  const size_t lim = (size_t)o.nx * (size_t)o.ny;
  while (u.t.size() < lim && u.at < n) {
    u.c.clear();
    u.walk(lim - u.t.size());
    par_for(u.c.size(), Thumb<P>::make_one, &u);
    for (ThTile& x : u.c) {
      bool drop = !x.ok || u.t.size() >= lim;
      for (size_t i = 0; i < u.t.size() && !drop; i++) {
        ThTile& y = u.t[i];
        if (th_copy(y, x)) {  // (the larger one in its place)
          const ThTile z = y;
          y = x, x = z, drop = true;
        } else
          drop = th_copy(x, y);
      }
      if (drop) x.Quit();
      else u.t.push_back(x);
    }
  }
  r.n = u.t.size(), r.held = 0, r.w = r.h = 0;
  for (const ThTile& x : u.t) r.held += x.held;
  if (r.n == 1 && u.t[0].tp) {
    r.w = u.t[0].w, r.h = u.t[0].h;
    out.append(u.t[0].tp, u.t[0].tn);
  } else if (r.n) {
    // (one image: its own size; the columns and rows no image reaches left out)
    const int nx = (int)Min(r.n, (size_t)o.nx), cw = r.n == 1 ? u.t[0].w : o.w, ch = r.n == 1 ? u.t[0].h : o.h;
    r.w = nx * cw, r.h = (int)((r.n + (size_t)nx - 1) / (size_t)nx) * ch;
    Buf<u8> s;
    s.Init(), s.resize(3 * (size_t)r.w * (size_t)r.h);
    memset(s.p, 128, s.size());
    bool grey = true;
    for (size_t i = 0; i < r.n; i++) {
      const ThTile& x = u.t[i];
      const size_t X = i % (size_t)nx * (size_t)cw + (size_t)(cw - x.w) / 2, Y = i / (size_t)nx * (size_t)ch + (size_t)(ch - x.h) / 2;
      for (int y = 0; y < x.h; y++) memcpy(s.p + 3 * ((Y + (size_t)y) * (size_t)r.w + X), x.px + 3 * (size_t)y * (size_t)x.w, 3 * (size_t)x.w);
      grey = grey && x.grey;
    }
    ThEnc* e = (ThEnc*)mem_alloc(sizeof(ThEnc));
    e->o.Init(), e->acc = 0, e->nb = 0;
    e->make(s.p, r.w, r.h, grey);
    out.swap(e->o);
    e->o.Quit(), mem_free(e), s.Quit();
  }
  for (ThTile& x : u.t) x.Quit();
  u.t.Quit(), u.c.Quit(), u.skip.Quit(), u.st.Quit();
}
static void thumb_make(const PjSrc& in, const ThumbOpt& o, Buf<u8>& out, ThumbInfo& r) {
  pj_on(in, [&](auto p, u64 n) { thumb_of(in, p, n, o, out, r); });
}
