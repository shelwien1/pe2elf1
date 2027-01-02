// exjpeg - minimal baseline JPEG container: coefficient-level reader and writer
#pragma once
#include "model.hpp"

static const byte zigzag[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

static const byte META_TAG[8] = {'E', 'X', 'J', 'P', 'E', 'G', 0, 0};
enum { META_MARKER = 0xEF }; // APP15

struct JpegImage {
  Params P;
  Coefs K[3];
  Bytes meta;
  bool adobe_rgb = false;
};

// ---- writer ------------------------------------------------------------------------------------

struct HuffEnc {
  u32 freq[257];
  byte bits[17];
  std::vector<byte> vals;
  u16 code[256];
  byte len[256];
  HuffEnc() { memset(this->freq, 0, sizeof freq); }
  // optimal lengths limited to 16 bits (ITU T.81 annex K.2)
  void build() {
    int cs[257], oth[257];
    u32 f[257];
    memcpy(f, freq, sizeof f);
    f[256] = 1;
    memset(cs, 0, sizeof cs);
    for(int &o : oth)
      o = -1;
    for(;;) {
      int a = -1, b = -1;
      for(int i = 0; i < 257; i++)
        if(f[i] && (a < 0 || f[i] <= f[a]))
          a = i;
      for(int i = 0; i < 257; i++)
        if(f[i] && i != a && (b < 0 || f[i] <= f[b]))
          b = i;
      if(b < 0)
        break;
      f[a] += f[b];
      f[b] = 0;
      for(cs[a]++; oth[a] >= 0;)
        a = oth[a], cs[a]++;
      oth[a] = b;
      for(cs[b]++; oth[b] >= 0;)
        b = oth[b], cs[b]++;
    }
    int n[258] = {};
    for(int i = 0; i < 257; i++)
      if(cs[i])
        n[cs[i]]++;
    for(int i = 257; i > 16; i--)
      while(n[i] > 0) {
        int j = i - 2;
        while(!n[j])
          j--;
        n[i] -= 2;
        n[i - 1]++;
        n[j + 1] += 2;
        n[j]--;
      }
    int i = 16;
    while(i > 0 && !n[i])
      i--;
    if(i > 0)
      n[i]--; // drop the reserved all-ones code
    for(int k = 0; k <= 16; k++)
      bits[k] = byte(n[k]);
    vals.clear();
    for(int k = 1; k < 258; k++)
      for(int s = 0; s < 256; s++)
        if(cs[s] == k)
          vals.push_back(byte(s));
    memset(len, 0, sizeof len);
    int c = 0, p = 0;
    for(int k = 1; k <= 16; k++, c <<= 1)
      for(int j = 0; j < bits[k]; j++) {
        code[vals[p]] = u16(c++);
        len[vals[p++]] = byte(k);
      }
  }
};

struct BitWriter {
  Bytes &o;
  u64 a = 0;
  int n = 0;
  void put(u32 v, int l) {
    a = (a << l) | v;
    n += l;
    while(n >= 8) {
      byte b = byte(a >> (n - 8));
      n -= 8;
      o.push_back(b);
      if(b == 0xFF)
        o.push_back(0);
    }
  }
  void flush() {
    if(n)
      put((1u << (8 - n)) - 1, 8 - n);
  }
};

inline int nbits(int v) {
  v = abs(v);
  int n = 0;
  while(v)
    n++, v >>= 1;
  return n;
}

template <class DC, class AC> void code_block(const s16 *b, int &pred, DC dc, AC ac) {
  int d = b[0] - pred;
  pred = b[0];
  int s = nbits(d);
  dc(s, d < 0 ? d + (1 << s) - 1 : d, s);
  int run = 0;
  for(int k = 1; k < 64; k++) {
    int v = b[zigzag[k]];
    if(!v) {
      run++;
      continue;
    }
    for(; run > 15; run -= 16)
      ac(0xF0, 0, 0);
    s = nbits(v);
    ac(run << 4 | s, v < 0 ? v + (1 << s) - 1 : v, s);
    run = 0;
  }
  if(run)
    ac(0, 0, 0);
}

inline Bytes write_jpeg(const JpegImage &J, const Bytes &meta) {
  const Params &P = J.P;
  Bytes o;
  auto w8 = [&](int v) { o.push_back(byte(v)); };
  auto w16 = [&](int v) {
    w8(v >> 8);
    w8(v);
  };
  auto mark = [&](int m, int len) {
    w8(0xFF);
    w8(m);
    w16(len);
  };
  w8(0xFF);
  w8(0xD8);
  bool rgb = P.color == COL_RGB;
  if(rgb) {
    mark(0xEE, 14);
    for(char c : {'A', 'd', 'o', 'b', 'e'})
      w8(c);
    w16(100);
    w16(0);
    w16(0);
    w8(0);
  } else {
    mark(0xE0, 16);
    for(char c : {'J', 'F', 'I', 'F', '\0'})
      w8(c);
    w16(0x0101);
    w8(0);
    w16(1);
    w16(1);
    w8(0);
    w8(0);
  }
  const size_t CH = 65533 - 8;
  for(size_t i = 0; i < meta.size(); i += CH) {
    size_t n = std::min(CH, meta.size() - i);
    mark(META_MARKER, int(n + 10));
    o.insert(o.end(), META_TAG, META_TAG + 8);
    o.insert(o.end(), meta.begin() + i, meta.begin() + i + n);
  }
  // quant tables, shared when equal
  int qi[3] = {0, 0, 0}, nq = 0, first[3];
  bool ext = false;
  for(int c = 0; c < P.nc; c++) {
    int k = 0;
    while(k < nq && memcmp(P.q[first[k]], P.q[c], sizeof P.q[c]))
      k++;
    if(k == nq)
      first[nq++] = c;
    qi[c] = k;
  }
  for(int k = 0; k < nq; k++) {
    const u16 *q = P.q[first[k]];
    bool w = false;
    for(int i = 0; i < 64; i++)
      w |= q[i] > 255;
    ext |= w;
    mark(0xDB, w ? 131 : 67);
    w8((w ? 16 : 0) | k);
    for(int i = 0; i < 64; i++)
      w ? w16(q[zigzag[i]]) : w8(q[zigzag[i]]);
  }
  // coefficient ranges beyond baseline cannot occur: callers clip to -1024(DC)/-1023(AC)..1023
  mark(ext ? 0xC1 : 0xC0, 8 + 3 * P.nc);
  w8(8);
  w16(P.H);
  w16(P.W);
  w8(P.nc);
  for(int c = 0; c < P.nc; c++) {
    w8(rgb ? "RGB"[c] : c + 1);
    w8(c || P.nc == 1 ? 0x11 : P.hs << 4 | P.vs);
    w8(qi[c]);
  }
  HuffEnc H[4]; // dc0 ac0 dc1 ac1
  auto scan = [&](auto &&fn) {
    int pred[3] = {0, 0, 0};
    for(int my = 0; my < P.mcuy(); my++)
      for(int mx = 0; mx < P.mcux(); mx++)
        for(int c = 0; c < P.nc; c++) {
          int h = (c || P.nc == 1) ? 1 : P.hs, v = (c || P.nc == 1) ? 1 : P.vs;
          for(int y = 0; y < v; y++)
            for(int x = 0; x < h; x++)
              fn(J.K[c].at(mx * h + x, my * v + y), pred[c], (c && !rgb) ? 2 : 0);
        }
  };
  scan([&](const s16 *b, int &p, int t) { code_block(b, p, [&](int s, int, int) { H[t].freq[s]++; }, [&](int s, int, int) { H[t + 1].freq[s]++; }); });
  int nh = P.nc > 1 && !rgb ? 4 : 2;
  for(int k = 0; k < nh; k++) {
    H[k].build();
    mark(0xC4, int(19 + H[k].vals.size()));
    w8((k & 1) << 4 | k >> 1);
    for(int i = 1; i <= 16; i++)
      w8(H[k].bits[i]);
    o.insert(o.end(), H[k].vals.begin(), H[k].vals.end());
  }
  mark(0xDA, 6 + 2 * P.nc);
  w8(P.nc);
  for(int c = 0; c < P.nc; c++) {
    w8(rgb ? "RGB"[c] : c + 1);
    w8((c && !rgb) ? 0x11 : 0);
  }
  w8(0);
  w8(63);
  w8(0);
  BitWriter B{o};
  scan([&](const s16 *b, int &p, int t) {
    auto em = [&](HuffEnc &h) {
      return [&](int s, int v, int n) {
        B.put(h.code[s], h.len[s]);
        if(n)
          B.put(v, n);
      };
    };
    code_block(b, p, em(H[t]), em(H[t + 1]));
  });
  B.flush();
  w8(0xFF);
  w8(0xD9);
  return o;
}

// ---- reader (baseline / extended sequential Huffman) ----------------------------------------------

struct HuffDec {
  int maxc[18], off[18];
  byte vals[256];
  bool ok = false;
};

inline JpegImage read_jpeg(const Bytes &f) {
  JpegImage J;
  Params &P = J.P;
  memset(&P, 0, sizeof P);
  size_t i = 0, n = f.size();
  auto g8 = [&]() -> int {
    if(i >= n)
      fail("jpeg: unexpected end of file");
    return f[i++];
  };
  auto g16 = [&]() {
    int a = g8();
    return a << 8 | g8();
  };
  if(g8() != 0xFF || g8() != 0xD8)
    fail("jpeg: no SOI marker");
  u16 qt[4][64] = {};
  HuffDec H[8];
  int id[3] = {}, hv[3] = {}, tq[3] = {}, rst = 0, adobe = -1;
  bool sof = false;
  for(;;) {
    int m = g8();
    if(m != 0xFF)
      fail("jpeg: marker expected");
    while((m = g8()) == 0xFF)
      ;
    if(m == 0xD9)
      fail("jpeg: no image data");
    size_t e = i;
    int len = g16();
    e += len;
    if(len < 2 || e > n)
      fail("jpeg: bad segment length");
    if(m == 0xDB)
      while(i < e) {
        int t = g8();
        if((t & 15) > 3)
          fail("jpeg: bad DQT");
        for(int k = 0; k < 64; k++)
          qt[t & 3][zigzag[k]] = u16(t >> 4 ? g16() : g8());
      }
    else if(m == 0xC4)
      while(i < e) {
        int t = g8();
        if((t & 0xEC))
          fail("jpeg: bad DHT");
        HuffDec &h = H[(t >> 4) * 4 + (t & 3)];
        int b[17], c = 0, p = 0;
        for(int k = 1; k <= 16; k++)
          b[k] = g8();
        for(int k = 1; k <= 16; k++, c <<= 1) {
          h.off[k] = p - c;
          c += b[k];
          p += b[k];
          h.maxc[k] = b[k] ? c - 1 : -1;
          if(c > (1 << k))
            fail("jpeg: bad DHT");
        }
        if(p > 256)
          fail("jpeg: bad DHT");
        for(int k = 0; k < p; k++)
          h.vals[k] = byte(g8());
        h.ok = true;
      }
    else if(m == 0xC0 || m == 0xC1) {
      if(g8() != 8)
        fail("jpeg: only 8-bit precision is supported");
      P.H = g16();
      P.W = g16();
      P.nc = g8();
      if(P.nc != 1 && P.nc != 3)
        fail("jpeg: unsupported number of components");
      if(!P.W || !P.H)
        fail("jpeg: empty image");
      for(int c = 0; c < P.nc; c++)
        id[c] = g8(), hv[c] = g8(), tq[c] = g8() & 3;
      sof = true;
    } else if((m >= 0xC2 && m <= 0xCF))
      fail("jpeg: only baseline Huffman streams are supported");
    else if(m == 0xDD)
      rst = g16();
    else if(m == 0xEE && len >= 14 && !memcmp(&f[i], "Adobe", 5))
      adobe = f[i + 11];
    else if(m == META_MARKER && len >= 10 && !memcmp(&f[i], META_TAG, 8))
      J.meta.insert(J.meta.end(), f.begin() + i + 8, f.begin() + e);
    else if(m == 0xDA) {
      if(!sof)
        fail("jpeg: SOS before SOF");
      int ns = g8();
      if(ns != P.nc)
        fail("jpeg: non-interleaved scans are not supported");
      int td[3], ta[3];
      for(int c = 0; c < ns; c++) {
        if(g8() != id[c])
          fail("jpeg: bad scan");
        int t = g8();
        td[c] = t >> 4 & 3;
        ta[c] = 4 + (t & 3);
      }
      i = e;
      P.hs = P.vs = 1;
      if(P.nc == 3) {
        P.hs = hv[0] >> 4;
        P.vs = hv[0] & 15;
        for(int c = 1; c < 3; c++) {
          if(hv[c] != hv[1])
            fail("jpeg: unsupported sampling");
        }
        int a = hv[1] >> 4, b = hv[1] & 15;
        if(!a || !b || P.hs % a || P.vs % b)
          fail("jpeg: unsupported sampling");
        if(a * b != 1) {
          if(P.hs == a && P.vs == b)
            fail("jpeg: unsupported sampling");
          fail("jpeg: unsupported sampling");
        }
      }
      if(P.hs > 4 || P.vs > 4 || P.hs == 3 || P.vs == 3 || !P.hs || !P.vs)
        fail("jpeg: unsupported sampling");
      J.adobe_rgb = P.nc == 3 && (adobe == 0 || (adobe < 0 && id[0] == 'R' && id[1] == 'G' && id[2] == 'B'));
      for(int c = 0; c < P.nc; c++) {
        memcpy(P.q[c], qt[tq[c]], sizeof qt[0]);
        J.K[c].init(P.bw(c), P.bh(c));
      }
      u32 a = 0;
      int nb = 0;
      auto bit = [&]() -> int {
        if(!nb) {
          int b = i < n ? f[i] : 0xFF;
          if(b == 0xFF) {
            if(i + 1 < n && f[i + 1] == 0)
              i += 2;
            else
              b = 0;
          } else
            i++;
          a = u32(b);
          nb = 8;
        }
        return a >> --nb & 1;
      };
      auto sym = [&](const HuffDec &h) -> int {
        if(!h.ok)
          fail("jpeg: missing Huffman table");
        int c = 0;
        for(int k = 1; k <= 16; k++) {
          c = c << 1 | bit();
          if(h.maxc[k] >= 0 && c <= h.maxc[k] && c + h.off[k] >= 0)
            return h.vals[(c + h.off[k]) & 255];
        }
        fail("jpeg: bad Huffman code");
      };
      auto ext = [&](int s) {
        if(!s)
          return 0;
        int v = 0;
        for(int k = 0; k < s; k++)
          v = v << 1 | bit();
        return v < (1 << (s - 1)) ? v - (1 << s) + 1 : v;
      };
      int pred[3] = {0, 0, 0}, cnt = 0;
      for(int my = 0; my < P.mcuy(); my++)
        for(int mx = 0; mx < P.mcux(); mx++, cnt++) {
          if(rst && cnt && cnt % rst == 0) {
            nb = 0;
            while(i + 1 < n && !(f[i] == 0xFF && f[i + 1] >= 0xD0 && f[i + 1] <= 0xD7))
              i++;
            i += 2;
            pred[0] = pred[1] = pred[2] = 0;
          }
          for(int c = 0; c < P.nc; c++) {
            int h = (c || P.nc == 1) ? 1 : P.hs, v = (c || P.nc == 1) ? 1 : P.vs;
            for(int y = 0; y < v; y++)
              for(int x = 0; x < h; x++) {
                s16 *b = J.K[c].at(mx * h + x, my * v + y);
                b[0] = s16(pred[c] += ext(sym(H[td[c]]) & 15));
                for(int k = 1; k < 64; k++) {
                  int s = sym(H[ta[c]]);
                  if(!(s & 15)) {
                    if(s != 0xF0)
                      break;
                    k += 15;
                    continue;
                  }
                  k += s >> 4;
                  if(k > 63)
                    fail("jpeg: bad AC run");
                  b[zigzag[k]] = s16(ext(s & 15));
                }
              }
          }
        }
      return J;
    }
    i = e;
  }
}
