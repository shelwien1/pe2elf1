// exjpeg - serialization of everything the JPEG does not carry: decoder model, BMP layout, residual

enum { META_VERSION = 2 }; // 1: residual coded without prediction

struct Meta {
  int ox = 0, oy = 0;
  bool gray3 = false;
}; // gray3: R=G=B pixels coded as one component

class MetaCodec {
  Coder &C;
  bool enc;
  Coder::Ctx n0, n1, n2, hdr{1024}, raw{65536};

public:
  explicit MetaCodec(Coder &c) : C(c), enc(c.encoding()) {}

  void fields(Params &P, Bmp &B, Meta &M) {
    auto num = [&](int &v, Coder::Ctx &x) { v = int(C.num(u32(v), x)); };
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
    int pl = int(B.prefix.size()) - 54, sl = int(B.suffix.size());
    if(B.bpp == 8)
      pl -= 1024;
    v = pl >= 0 ? pl * 2 : -pl * 2 - 1;
    num(v, n2);
    pl = (v & 1 ? -(v + 1) / 2 : v / 2) + 54 + (B.bpp == 8 ? 1024 : 0);
    num(sl, n2);
    if(pl < 54 || pl > (1 << 28) || sl < 0 || sl > (1 << 30))
      fail("damaged metainfo");
    size_t st = B.stride(), pw = st - size_t(B.W) * B.bpp / 8;
    Bytes d = B.default_prefix(pl, pl + st * B.H + sl);
    B.prefix.resize(pl);
    B.suffix.resize(sl);
    // header: runs of correctly predicted bytes, then a literal
    for(int i = 0; i < pl;) {
      int r = 0;
      if(enc)
        while(i + r < pl && B.prefix[i + r] == d[i + r])
          r++;
      num(r, n2);
      if(r < 0 || r > pl - i)
        fail("damaged metainfo");
      for(; r; r--, i++)
        B.prefix[i] = d[i];
      if(i < pl)
        B.prefix[i] = byte(C.sym8(B.prefix[i], &hdr.t[0])), i++;
    }
    bytes(B.suffix);
    v = !B.pad.empty();
    num(v, n0);
    if(v) {
      B.pad.resize(pw * B.H);
      bytes(B.pad);
    }
    if(B.bpp == 32) {
      size_t n = size_t(B.W) * B.H;
      bool same = true;
      if(enc)
        for(byte a : B.alpha)
          same &= a == B.alpha[0];
      v = !same;
      num(v, n0);
      byte a = enc ? B.alpha[0] : 0;
      if(!v) {
        a = byte(C.sym8(a, &hdr.t[256]));
        B.alpha.assign(n, a);
      } else {
        B.alpha.resize(n);
        plane8(B.alpha, B.W, B.H);
      }
    }
  }

  // residual px-pred, for a window at ox,oy of the decoded JPEG
  void residual(int version, std::vector<byte> &px, const std::vector<byte> &pred, const Params &P, const Coefs *K, int W, int H, int ox, int oy) {
    if(version == 1)
      return plain(px, pred, W, H, P.nc, ox, oy);
    if(C.num(px != pred, n0))
      ResidualCoder(C).run(px, pred, lost_fraction(P, K, pred, ox, oy, W, H), W, H, P.nc, ox, oy);
    else
      px = pred;
  }
  // without prediction; contexts come from already coded neighbours and the other channels of the pixel
  void plain(std::vector<byte> &px, const std::vector<byte> &pred, int W, int H, int nc, int ox, int oy) {
    int any = 0;
    if(enc)
      any = px != pred;
    any = C.num(any, n0);
    if(!any) {
      px = pred;
      return;
    }
    px.resize(pred.size());
    const int S = W * nc;
    std::vector<s16> e(size_t(S + 4 * nc) * 3, 0);
    s16 *R[3];
    for(int i = 0; i < 3; i++)
      R[i] = &e[size_t(S + 4 * nc) * i + 2 * nc];
    int bw = cdiv(ox % 8 + W, 8), dx = ox & 7, dy = oy & 7;
    std::vector<byte> fu(bw + 2, 0), fc(bw + 2, 0);
    Coder::Ctx blk(8 * 3), z1(3 * 81 * 3), z2(3 * 32), z3(3 * 125), sg(3 * 27 * 3), m1(3 * 12 * 40), m2(3 * 9 * 40), eg;
    Coder::Mix mz(4, 3 * 3), mm(3, 3 * 3);
    auto cl = [](int v, int a) { return iclamp(v, -a, a); };
    auto q = [](int s) { return s < 3 ? s : s < 5 ? 3 : s < 8 ? 4 : s < 12 ? 5 : s < 20 ? 6 : s < 32 ? 7 : s < 56 ? 8 : s < 96 ? 9 : s < 200 ? 10 : 11; };
    for(int y = 0; y < H; y++) {
      if(y == 0 || ((y + dy) & 7) == 0) {
        fu.swap(fc);
        int y1 = std::min(H, ((y + dy) | 7) + 1 - dy); // flags of blocks with any difference
        for(int b = 0; b < bw; b++) {
          int f = 0;
          if(enc)
            for(int j = y; j < y1 && !f; j++) {
              int a = std::max(0, b * 8 - dx), z = std::min(W, b * 8 + 8 - dx);
              f = memcmp(&px[(size_t(j) * W + a) * nc], &pred[(size_t(j) * W + a) * nc], size_t(z - a) * nc) != 0;
            }
          fc[b + 1] = byte(C.bit(f, blk.t[fc[b] + 2 * fu[b + 1] + 4 * fu[b + 2]]));
        }
      }
      s16 *r = R[y % 3], *u = R[(y + 2) % 3], *uu = R[(y + 1) % 3];
      const byte *p = &pred[size_t(y) * S];
      byte *d = &px[size_t(y) * S];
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
          int t3 = (std::min(abs(w), 2) * 3 + std::min(abs(n), 2)) * 9 + std::min(abs(p1), 2) * 3 + std::min(abs(p2), 2);
          Coder::Cnt *cz[4] = {&z1.t[(t3 * 3 + c) % z1.t.size()], &z2.t[c * 32 + qs * 2 + (p1 || p2)], &z3.t[c * 125 + (cl(p1, 2) + 2) * 25 + (cl(p2, 2) + 2) * 5 + std::min(abs(w), 1) * 2 + std::min(abs(n), 1)], &z2.t[c * 32 + 28 + (p[i] == 0 || p[i] == 255)]};
          int nz = C.mix<4>(v != 0, cz, mz, c * 3 + (p1 || p2 ? 2 : sum != 0));
          if(nz) {
            int s = C.bit(v < 0, sg.t[c * 81 + (cl(p1, 1) + 1) * 27 + (cl(p2, 1) + 1) * 9 + (cl(w, 1) + 1) * 3 + cl(n, 1) + 1]);
            int m = abs(v) - 1, k = 0, a = std::min(c ? std::max(abs(p1), abs(p2)) : 0, 8);
            for(; k < 24; k++) {
              Coder::Cnt *cm[3] = {&m1.t[(c * 12 + qs) * 40 + k], &m2.t[(c * 9 + a) * 40 + k], &m1.t[(c * 12 + qs) * 40 + 39]};
              if(!C.mix<3>(k < m, cm, mm, c * 3 + (k > 2 ? 2 : k > 0)))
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
  void bytes(Bytes &b) {
    int p = 0;
    for(byte &v : b) {
      v = byte(C.sym8(v, &raw.t[p * 256]));
      p = v;
    }
  }
  void plane8(Bytes &b, int W, int H) {
    for(int y = 0; y < H; y++)
      for(int x = 0; x < W; x++) {
        size_t i = size_t(y) * W + x;
        int a = x ? b[i - 1] : y ? b[i - W] : 0, n = y ? b[i - W] : a;
        Coder::Ctx &E = eq;
        if(E.t.empty())
          E.t.resize(4);
        int s = C.bit(b[i] == a, E.t[a == n]);
        b[i] = s ? byte(a) : byte(C.sym8(b[i], &raw.t[n * 256]));
      }
  }
  Coder::Ctx eq;
};
