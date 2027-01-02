// exjpeg - binary arithmetic coder with logistic mixing of adaptive bit models.
// One class serves both directions: bit(v,...) encodes v, or ignores it and returns the decoded bit.
#pragma once
#include "common.hpp"

struct LogTab {
  int sq[4096];
  s16 st[4096];
  LogTab() {
    for(int i = 0; i < 4096; i++)
      sq[i] = int(65536.0 / (1.0 + exp(-(i - 2048) / 256.0)) + 0.5);
    int p = 0;
    for(int i = 0; i < 4096; i++) {
      while(p < 4095 && sq[p] < i * 16 + 8)
        p++;
      st[i] = s16(p - 2048);
    }
  }
  static const LogTab &get() {
    static const LogTab t;
    return t;
  }
};

class Coder {
  typedef int64_t s64;
  Bytes *out = nullptr;
  const Bytes *in = nullptr;
  size_t ip = 0;
  u32 x1 = 0, x2 = ~0u, x = 0;
  bool enc;
  const LogTab &L = LogTab::get();

public:
  struct Cnt {
    u16 p = 32768;
    u16 n = 0;
  }; // 16-bit probability + hit count (adaptation rate)
  struct Ctx {
    std::vector<Cnt> t;
    explicit Ctx(size_t n = 0) : t(n) {}
  };
  struct Mix {
    std::vector<int> w;
    int n;
    Mix(int inputs, int sets) : w(size_t(inputs) * sets, 65536 / inputs * 5 / 4), n(inputs) {}
  };
  explicit Coder(Bytes &o) : out(&o), enc(true) {}
  Coder(const Bytes &i, size_t pos) : in(&i), ip(pos), enc(false) {
    for(int k = 0; k < 4; k++)
      x = x << 8 | next();
  }
  bool encoding() const { return enc; }
  int next() { return ip < in->size() ? (*in)[ip++] : 0; }
  bool overrun() const { return !enc && ip >= in->size() + 1; }

  int raw(int bit, u32 p16) { // p16 = P(1) in 1/65536
    p16 = p16 < 32 ? 32 : p16 > 65504 ? 65504 : p16;
    u32 r = x2 - x1, m = x1 + u32((u64(r) * p16) >> 16);
    if(!enc)
      bit = x <= m;
    if(bit)
      x2 = m;
    else
      x1 = m + 1;
    while(!((x1 ^ x2) >> 24)) {
      if(enc)
        out->push_back(byte(x2 >> 24));
      else
        x = x << 8 | next();
      x1 <<= 8;
      x2 = x2 << 8 | 255;
    }
    return bit;
  }
  static void upd(Cnt &c, int bit, int lim = 250) {
    int t = bit ? 65535 : 0;
    c.p = u16(int(c.p) + (t - int(c.p)) * 2 / (2 * c.n + 3));
    if(c.n < lim)
      c.n++;
  }
  int bit(int b, Cnt &c) {
    b = raw(b, c.p);
    upd(c, b);
    return b;
  }
  template <int N> int mix(int b, Cnt *const (&c)[N], Mix &m, int set) {
    int s[N];
    int *w = &m.w[size_t(set) * N];
    s64 dot = 0;
    for(int i = 0; i < N; i++) {
      s[i] = L.st[c[i]->p >> 4];
      dot += s64(w[i]) * s[i];
    }
    int q = iclamp(int(dot >> 16), -2047, 2047), p = L.sq[q + 2048];
    b = raw(b, u32(p));
    int err = ((b ? 65535 : 0) - p);
    for(int i = 0; i < N; i++) {
      w[i] += int((s64(s[i]) * err + (1 << 14)) >> 15) * 3 / 8;
      upd(*c[i], b);
    }
    return b;
  }
  // unsigned number, Elias-gamma with adaptive bits
  u32 num(u32 v, Ctx &c) {
    if(c.t.size() < 1200)
      c.t.resize(1200);
    int k = 0;
    if(enc)
      while((u64(v) + 1) >> (k + 1))
        k++;
    int i = 0;
    while(bit(i < k, c.t[i]))
      if(++i > 32)
        fail("damaged metainfo");
    u64 r = 1;
    for(int j = i - 1; j >= 0; j--)
      r = r << 1 | u64(bit(int((u64(v) + 1) >> j & 1), c.t[40 + i * 33 + std::min(i - 1 - j, 32)]));
    return u32(r - 1);
  }
  int sym8(int v, Cnt *t) {
    int c = 1;
    for(int j = 7; j >= 0; j--)
      c = c << 1 | bit(v >> j & 1, t[c]);
    return c & 255;
  }
  // top bytes of x1 and x2 differ here; the decoder continues with zero bytes past the end
  void flush() { out->push_back(byte((x1 >> 24) + 1)); }
};
