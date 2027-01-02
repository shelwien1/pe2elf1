// exjpeg - serialization of everything the JPEG does not carry: decoder model, BMP layout, residual

enum { META_VERSION = 2 }; // 1: residual coded without prediction

struct Meta {
  int ox = 0, oy = 0;
  bool gray3 = false;
}; // gray3: R=G=B pixels coded as one component

class MetaCodec {
  Coder &C;
  bool enc;
  typedef Coder::Cnt Cnt;
  Coder::Num n0, n1, n2;
  Cnt hdr[2][256], raw[256][256], eq[2];

public:
  explicit MetaCodec(Coder &c) : C(c), enc(c.encoding()) {}

  // all numbers
  void fields(Params &P, Bmp &B, Meta &M) {
    int v;
    num(P.idct, n0);
    num(P.ups, n0);
    num(P.color, n0);
    if(P.idct >= IDCT_N || P.ups >= UPS_N || P.color >= COL_N || !valid_model(P))
      fail("damaged metainfo");
    if((P.nc == 1) != (P.color == COL_GRAY))
      fail("metainfo does not match the JPEG");
    num(M.ox, n1);
    num(M.oy, n1);
    v = P.W - M.ox - B.W;
    num(v, n1);
    B.W = P.W - M.ox - v;
    v = P.H - M.oy - B.H;
    num(v, n1);
    B.H = P.H - M.oy - v;
    if(B.W <= 0 || B.H <= 0 || M.ox < 0 || M.oy < 0 || M.ox + B.W > P.W || M.oy + B.H > P.H)
      fail("damaged metainfo");
    v = B.bpp / 8 - 1;
    num(v, n0);
    B.bpp = v * 8 + 8;
    if(v != 0 && v != 2 && v != 3)
      fail("damaged metainfo");
    v = B.topdown;
    num(v, n0);
    B.topdown = v != 0;
    v = M.gray3;
    num(v, n0);
    M.gray3 = v != 0;
    B.nc = B.bpp == 8 ? 1 : 3;
    if((P.nc == 1) != (B.nc == 1 || M.gray3))
      fail("damaged metainfo");
    int pl = int(B.pre) - 54, sl = int(B.suf);
    if(B.bpp == 8)
      pl -= 1024;
    v = pl >= 0 ? pl * 2 : -pl * 2 - 1;
    num(v, n2);
    pl = (v & 1 ? -(v + 1) / 2 : v / 2) + 54 + (B.bpp == 8 ? 1024 : 0);
    num(sl, n2);
    if(pl < 54 || pl > (1 << 28) || sl < 0 || sl > (1 << 30))
      fail("damaged metainfo");
    B.pre = pl;
    B.suf = sl;
  }

  // all bytes of the BMP which are no samples, after fields(); B.f = memory for the file
  void extra(Bmp &B) {
    byte h[54];
    B.header(h);
    const int pl = int(B.pre);
    // header: runs of correctly predicted bytes, then a literal
    auto d = [&](int i) { return i < 54 ? h[i] : B.bpp == 8 && (i - 54) % 4 < 3 ? byte((i - 54) / 4) : byte(0); };
    for(int i = 0; i < pl;) {
      int r = 0;
      if(enc)
        while(i + r < pl && B.f[i + r] == d(i + r))
          r++;
      num(r, n2);
      if(r < 0 || r > pl - i)
        fail("damaged metainfo");
      for(; r; r--, i++)
        B.f[i] = d(i);
      if(i < pl)
        B.f[i] = byte(C.sym8(B.f[i], hdr[0])), i++;
    }
    int p = 0;
    auto next = [&](byte &v) { v = byte(p = C.sym8(v, raw[p])); };
    for(byte *s = B.f + B.total() - B.suf, *e = s + B.suf; s < e; s++)
      next(*s);
    int v = enc && B.padded();
    num(v, n0);
    p = 0;
    for(int y = 0; y < B.H; y++)
      for(byte *s = B.row(y) + B.used(), *e = B.row(y) + B.stride(); s < e; s++)
        v ? next(*s) : void(*s = 0);
    if(B.bpp == 32) {
      v = enc && !B.flat_alpha();
      num(v, n0);
      int a = enc ? B.row(0)[3] : 0;
      if(!v)
        a = C.sym8(a, hdr[1]);
      for(int y = 0; y < B.H; y++)
        for(int x = 0; x < B.W; x++) {
          byte &b = B.row(y)[x * 4 + 3];
          if(v) {
            const int l = x ? (&b)[-4] : y ? B.row(y - 1)[3] : 0, n = y ? B.row(y - 1)[x * 4 + 3] : l;
            a = C.bit(b == l, eq[l == n]) ? l : C.sym8(b, raw[n]);
          }
          b = byte(a);
        }
    }
  }

  // residual px-pred, for a window at ox,oy of the decoded JPEG
  void residual(int version, byte *px, const View &pred, const Params &P, const Coefs *K, int W, int H, int ox, int oy) {
    if(version == 1)
      return plain(px, pred, W, H, P.nc, ox, oy);
    if(!any(px, pred, W * P.nc, H))
      return;
    Buf<s16> frac(size_t(W) * H * P.nc);
    lost_fraction(P, K, pred, ox, oy, W, H, frac.p);
    ResidualCoder(C).run(px, pred, frac.p, W, H, P.nc, ox, oy);
  }
  // without prediction; contexts come from already coded neighbours and the other channels of the pixel
  void plain(byte *px, const View &pred, int W, int H, int nc, int ox, int oy) {
    const int S = W * nc;
    if(!any(px, pred, S, H))
      return;
    static s16 e[3][(MAX_SIZE + 4) * 3];
    s16 *R[3];
    for(int i = 0; i < 3; i++)
      memset(e[i], 0, (S + 4 * nc) * sizeof(s16)), R[i] = e[i] + 2 * nc;
    int bw = cdiv(ox % 8 + W, 8), dx = ox & 7, dy = oy & 7;
    byte flag[2][MAX_BLOCKS + 2] = {}, *fu = flag[0], *fc = flag[1];
    Cnt blk[8 * 3], z1[3 * 81 * 3], z2[3 * 32], z3[3 * 125], sg[3 * 27 * 3], m1[3 * 12 * 40], m2[3 * 9 * 40];
    Coder::Num eg;
    Coder::Mix<4, 3 * 3> mz;
    Coder::Mix<3, 3 * 3> mm;
    auto cl = [](int v, int a) { return iclamp(v, -a, a); };
    auto q = [](int s) { return s < 3 ? s : s < 5 ? 3 : s < 8 ? 4 : s < 12 ? 5 : s < 20 ? 6 : s < 32 ? 7 : s < 56 ? 8 : s < 96 ? 9 : s < 200 ? 10 : 11; };
    for(int y = 0; y < H; y++) {
      if(y == 0 || ((y + dy) & 7) == 0) {
        swap(fu, fc);
        int y1 = min(H, ((y + dy) | 7) + 1 - dy); // flags of blocks with any difference
        for(int b = 0; b < bw; b++) {
          int f = 0;
          if(enc)
            for(int j = y; j < y1 && !f; j++) {
              int a = max(0, b * 8 - dx), z = min(W, b * 8 + 8 - dx);
              f = memcmp(px + (size_t(j) * W + a) * nc, pred.row(j) + a * nc, size_t(z - a) * nc) != 0;
            }
          fc[b + 1] = byte(C.bit(f, blk[fc[b] + 2 * fu[b + 1] + 4 * fu[b + 2]]));
        }
      }
      s16 *r = R[y % 3], *u = R[(y + 2) % 3], *uu = R[(y + 1) % 3];
      const byte *p = pred.row(y);
      byte *d = px + size_t(y) * S;
      for(int x = 0; x < W; x++)
        for(int c = 0; c < nc; c++) {
          int i = x * nc + c;
          if(!fc[(x + dx) / 8 + 1]) {
            d[i] = p[i];
            r[i] = 0;
            continue;
          }
          int w = r[i - nc], n = u[i], ne = u[i + nc], nw = u[i - nc], ww = r[i - 2 * nc], nn = uu[i], p1 = c ? r[i - 1] : 0, p2 = c > 1 ? r[i - 2] : 0;
          int sum = 2 * abs(w) + 2 * abs(n) + abs(ne) + abs(nw) + abs(ww) + abs(nn), qs = q(sum), v = enc ? int(d[i]) - p[i] : 0;
          int t3 = (min(abs(w), 2) * 3 + min(abs(n), 2)) * 9 + min(abs(p1), 2) * 3 + min(abs(p2), 2);
          Cnt *cz[4] = {&z1[t3 * 3 + c], &z2[c * 32 + qs * 2 + (p1 || p2)], &z3[c * 125 + (cl(p1, 2) + 2) * 25 + (cl(p2, 2) + 2) * 5 + min(abs(w), 1) * 2 + min(abs(n), 1)], &z2[c * 32 + 28 + (p[i] == 0 || p[i] == 255)]};
          int nz = C.mix(v != 0, cz, mz, c * 3 + (p1 || p2 ? 2 : sum != 0));
          if(nz) {
            int s = C.bit(v < 0, sg[c * 81 + (cl(p1, 1) + 1) * 27 + (cl(p2, 1) + 1) * 9 + (cl(w, 1) + 1) * 3 + cl(n, 1) + 1]);
            int m = abs(v) - 1, k = 0, a = min(c ? max(abs(p1), abs(p2)) : 0, 8);
            for(; k < 24; k++) {
              Cnt *cm[3] = {&m1[(c * 12 + qs) * 40 + k], &m2[(c * 9 + a) * 40 + k], &m1[(c * 12 + qs) * 40 + 39]};
              if(!C.mix(k < m, cm, mm, c * 3 + (k > 2 ? 2 : k > 0)))
                break;
            }
            if(k == 24)
              k += C.num(m - 24, eg);
            v = k + 1;
            if(s)
              v = -v;
          } else
            v = 0;
          int o = p[i] + v;
          if(o < 0 || o > 255)
            fail("damaged metainfo");
          d[i] = byte(o);
          r[i] = s16(v);
        }
    }
  }

private:
  void num(int &v, Coder::Num &x) { v = int(C.num(u32(v), x)); }
  // is there any difference? px becomes the same as pred if not
  bool any(byte *px, const View &pred, int S, int H) {
    bool d = false;
    if(enc)
      for(int y = 0; y < H && !d; y++)
        d = memcmp(px + size_t(y) * S, pred.row(y), S) != 0;
    d = C.num(d, n0) != 0;
    if(!d)
      for(int y = 0; y < H; y++)
        memcpy(px + size_t(y) * S, pred.row(y), S);
    return d;
  }
};
