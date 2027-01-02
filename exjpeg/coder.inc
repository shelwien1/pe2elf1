// exjpeg - binary arithmetic coder with logistic mixing of adaptive bit models.
// One class serves both directions: bit(v,...) encodes v, or ignores it and returns the decoded bit.

struct LogTab {
  int sq[4096];
  s16 st[4096];
  LogTab() {
    for(int i = 0; i < 4096; i++)
      sq[i] = squash_tab[i];
    int p = 0;
    for(int i = 0; i < 4096; i++) {
      while(p < 4095 && sq[p] < i * 16 + 8)
        p++;
      st[i] = s16(p - 2048);
    }
  }
};
static const LogTab log_tab;

class Coder {
  typedef int64_t s64;
  Bytes *out = nullptr;
  const byte *in = nullptr;
  size_t ip = 0, in_n = 0;
  u32 x1 = 0, x2 = ~0u, x = 0;
  bool enc;
  const LogTab &L = log_tab;

public:
  struct Cnt {
    u16 p = 32768;
    u16 n = 0;
  }; // 16-bit probability + hit count (adaptation rate)
  struct Num {
    Cnt t[1200];
  }; // for num()
  template <int N, int SETS> struct Mix { // N inputs
    int w[N * SETS];
    Mix() {
      for(int &v : w)
        v = 65536 / N * 5 / 4;
    }
  };
  explicit Coder(Bytes &o) : out(&o), enc(true) {}
  Coder(const byte *i, size_t n, size_t pos) : in(i), ip(pos), in_n(n), enc(false) {
    for(int k = 0; k < 4; k++)
      x = x << 8 | next();
  }
  bool encoding() const { return enc; }
  int next() { return ip < in_n ? in[ip++] : 0; }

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
        out->push(int(x2 >> 24));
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
  template <int N, int SETS> int mix(int b, Cnt *const (&c)[N], Mix<N, SETS> &m, int set) {
    int s[N];
    int *w = &m.w[set * N];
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
  u32 num(u32 v, Num &c) {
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
      r = r << 1 | u64(bit(int((u64(v) + 1) >> j & 1), c.t[40 + i * 33 + min(i - 1 - j, 32)]));
    return u32(r - 1);
  }
  int sym8(int v, Cnt *t) {
    int c = 1;
    for(int j = 7; j >= 0; j--)
      c = c << 1 | bit(v >> j & 1, t[c]);
    return c & 255;
  }
  // top bytes of x1 and x2 differ here; the decoder continues with zero bytes past the end
  void flush() { out->push(int(byte((x1 >> 24) + 1))); }
};
