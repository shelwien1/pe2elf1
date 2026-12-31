// jmodel.inc -- the coefficients of a JPEG part (PLAN.md 7.1, 7.6, 7.7):
// komla-jpeg -3's MModel::code_block, block by block in raster order, one
// component after another. Per block: the 7x7 interior's count of nonzeros
// (nz), its coefficients in zigzag order (ac), each edge's count (ne) and
// coefficients (ed), the DC residual (dc). Both directions run the same
// code; a value to code is read from the planes (ENC), a decoded one is
// written to them. (Included by pjpg.inc, inside namespace pj.)

// -DPJ_TRACE (test build, test/trace.py): the predictions of each block,
// in the words komla-jpeg's KJ_TRACE writes, to $PJ_TRACE_OUT
#ifdef PJ_TRACE
static FILE* pj_trace_f() {
  static FILE* f;  // (zero-initialized: no guard)
  if (!f) f = fopen(getenv("PJ_TRACE_OUT") ? getenv("PJ_TRACE_OUT") : "pj.trace", "w");
  return f;
}
#define PJ_TR(...) fprintf(pj_trace_f(), __VA_ARGS__)
#else
#define PJ_TR(...) ((void)0)
#endif

// a component's state while its blocks are coded: the plane, and of each
// block what later blocks read -- its count for the whole plane (the
// chroma read luma's), the rest for this block row and the one above
// A cut image's last scan (version 3): the MCU of that scan that block
// (bx, by) of a component belongs to (inter: interleaved, hs vs the
// component's sampling, mx the frame's MCUs across; else bw its blocks
// across, and a block past them in none). From cut_mcus of them on, the
// scan stopped; where no scan before it covered the component's DC or AC,
// the block has none.
INLINE u64 j_cut_mcu(bool inter, int hs, int vs, int mx, int bw, int bx, int by) {
  if (inter) return (u64)(by / vs) * (u64)mx + (u64)(bx / hs);
  return bx < bw ? (u64)by * (u64)bw + (u64)bx : ~(u64)0;
}

// a block's side information that later blocks read (one entry of
// JPlane's arrays below)
struct JSide {
  i16 border[32];
  i16 dcres;
  u8 eerr[14];
  u64 mask;
  u16 act;
  i64 cfl[4];
};

// a coded part's edges, one component's (version 7: a later part that
// continues it reads them past its own first row or column, JModel::
// stitch_open())
struct JEdgeC {
  int w, h, sx, sy;
  i32 q[64];
  short* bc;  // the bottom row's blocks (w)
  u8* bnz;
  JSide* bs;
  short* rc;  // the right column's (h): only the latest part's
  u8* rnz;
  JSide* rs;
};
struct JEdge {
  int nc;
  bool lst;  // the part continued the one before it to its left
  sz bytes;
  JEdgeC c[4];
};

// version 40: a block's predictions' errors, kept for the blocks after
// (j_loc_keep(): smoothed over the blocks around); 0 none (a prediction
// not made, or not coded)
struct JLocErr {
  i32 dc[8];        // the DC's predictions (the eighth 0)
  i32 ed[2][7][8];  // the edges': edge, coefficient 1..7, prediction
  i32 in[49];       // the interior fits', by position
  i64 bs[2];        // version 41: the block's errors (4 |e8| each) and those expected (code_block())
};

// log2(x) for x >= 1, in units of 2^-16 (its fraction's within 0.01)
inline u64 pj_lg(u64 x) {
  const int e = 63 - __builtin_clzll(x);
  const u64 f = (e >= 16 ? x >> (e - 16) : x << (16 - e)) - 65536;  // (log2(1 + f) ~ f + 0.34 f (1 - f))
  return (u64)e << 16 | (f + ((f * (65536 - f) >> 16) * 22282 >> 16));
}
struct JPlane;
static u64 j_blocks(int n, const JPlane* p);
struct JPlane {
  int w, h;           // blocks (whole MCUs)
  i32 q[64];          // natural order, at least 1
  u64 qm[64];         // j_divm() of each
  bool luma;
  int sx, sy;         // luma blocks per block, across and down
  bool dc_coded, ac_coded;
  int dc_w, dc_h, ac_w, ac_h;
  // a cut image (j_cut_mcu()): a block no scan reached is not coded
  bool cut_on, cut_inter, cut_dc, cut_ac, cut_tr;
  int cut_hs, cut_vs, cut_mx, cut_bw;
  u64 cut_k;
  // the cut scan's MCU of block (bx, by), j_cut_mcu() (of an image coded
  // transposed, version 20: of block (by, bx) as stored)
  u64 cut_mcu(int bx, int by) const { return cut_tr ? j_cut_mcu(cut_inter, cut_hs, cut_vs, cut_mx, cut_bw, by, bx) : j_cut_mcu(cut_inter, cut_hs, cut_vs, cut_mx, cut_bw, bx, by); }
  // version 22: the blocks no scan reached for the gaps (JInfo::gdead, as
  // stored: of an image coded transposed, block (by, bx)); null none
  const u8* gdead;
  bool gap_dead(int bx, int by) const { return gdead && gdead[cut_tr ? (sz)bx * h + by : (sz)by * w + bx]; }
  short* coef;        // the plane, natural order
  u8* nz77;           // per block
  // per block of two rows (by & 1)
  i16 (*border)[32];  // pixels (x8, level shifted) of rows 7 and 6, columns 7 and 6
  i16* dcres;         // the DC residual
  u8 (*eerr)[14];     // the edges' blended predictions' errors
  u64* mask;          // nonzeros by zigzag position
  u16* act;           // the sum of the absolute AC values
  i64 (*cfl)[4];      // chroma: sums for the scales from luma and the first chroma
  JLocErr* lerr;      // the predictions' errors
  // (version 120) the pixels (1/8 units, the DC's in, +-32767) for the
  // directional prediction (JModel::dp_fill()), and the coefficients they
  // are of (null none: emptied as the plane starts, JModel::code_plane())
  i16 (*dpx)[64];
  const short** dpt;
  bool l51;           // the DC's boundary medians, chroma's contexts from the luma unscaled (code_block(): a part of kL51Min blocks or more)
  // (each row has an entry at bx = -1 before it: the left column's)
  INLINE int ri(int bx, int by) const { return (by & 1) * (w + 1) + bx + 1; }
  // version 7: the blocks past the first row and column, from earlier parts
  // (JModel::stitch_open()): the row above (w), the column to the left (h),
  // the blocks above-left and above-right of the corners; null if none
  const short *top, *lft, *tlc, *trc;
  const u8 *tnz, *lnz;
  u8 tlnz, trnz;
  const JSide* lside;  // the left column's side information
  JSide* rsv;          // the right column's, kept as the rows are coded
  // version 8: the kept part's plane, of this part's form (the frame before
  // in Motion JPEG, JModel::tmp_open()); null if none
  const short* prev;
  bool prow;  // prev the row's blocks only (the kept part moved, JModel::tmp_row())
  void side_get(int r, JSide& s) const {
    memcpy(s.border, border[r], sizeof s.border), s.dcres = dcres[r], memcpy(s.eerr, eerr[r], sizeof s.eerr);
    s.mask = mask[r], s.act = act[r], memcpy(s.cfl, cfl[r], sizeof s.cfl);
  }
  void side_put(int r, const JSide& s) {
    memcpy(border[r], s.border, sizeof s.border), dcres[r] = s.dcres, memcpy(eerr[r], s.eerr, sizeof s.eerr);
    mask[r] = s.mask, act[r] = s.act, memcpy(cfl[r], s.cfl, sizeof s.cfl);
  }
};

// version 8: the pixels (x8, level shifted, as JPlane::border) of a row of
// w blocks, coef, into out (8 rows of w*8); (version 88) of a block, b,
// into o, its rows W apart
static INLINE void j_block_pixels(const short* b, const i32* q, i16* o, sz W) {
  i32 px[64];
  j_idct(b, q, px);
  const i32 d8 = (i32)b[0] * q[0];
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++) o[(sz)y * W + x] = (i16)q_clamp<i32>(px[y * 8 + x] + d8, -32768, 32767);
}
static void j_row_pixels(const short* coef, const i32* q, int w, i16* out) {
  for (int bx = 0; bx < w; bx++) j_block_pixels(coef + (sz)bx * 64, q, out + (sz)bx * 8, (sz)w * 8);
}
static INLINE i64 j_div_round(i64 a, i64 d) { return a >= 0 ? (a + d / 2) / d : -((-a + d / 2) / d); }
// the cubic (Keys, a = -1/2) weights of the pixels at -1, 0, 1, 2 for a
// point f/u past pixel 0, times 4096 (rounded; the second's making the
// sum 4096)
static void j_cubic(i64 f, i64 u, i32* w) {
  const i64 g = u - f, u3 = 2 * u * u * u;
  const i64 e[4] = {-f * g * g, 3 * f * f * f - 5 * f * f * u + u3, 3 * g * g * g - 5 * g * g * u + u3, -g * f * f};  // times 2 u^3
  for (int k = 0; k < 4; k++) w[k] = (i32)j_div_round(e[k] * 4096, u3);
  w[1] = 4096 - w[0] - w[2] - w[3];
}
// a block's DCT o quantized by the plane qp's steps (rounded; the same as
// dividing), clamped, into d (|o| < 2^20)
static INLINE void j_quantize(const i64* o, const JPlane& qp, short* d) {
  for (int k = 0; k < 64; k++) {
    const i32 v = (i32)o[k], qq = qp.q[k];
    const u32 n = (u32)(v >= 0 ? v : -v) + (u32)(qq / 2);
    const i32 t = (i32)j_div(n, (u32)qq, qp.qm[k]);
    d[k] = (short)q_clamp<i32>(v >= 0 ? t : -t, -32767, 32767);
  }
}
// row by of the blocks of a plane (w by h blocks) predicted from pixels
// (row(y) their row y, 0 <= y < h*8) moved by (dx, dy) quarter luma
// pixels, into out: the plane's pixel (x, y) is theirs at (x + dx / (4 sx),
// y + dy / (4 sy)) (sx, sy: luma pixels per pixel; between pixels, cubic,
// rounded; past the edges, the edges'), and each block the DCT of its
// pixels, quantized by q (rounded), clamped. The rows asked for are 11 in a
// row. (Blocks b0 to b1 - 1 of the row only, b1 < 0 its end: version 50)
// (quantized by the plane qp's q, rounded; the same as dividing)
template <class R>
static void j_moved_row(R row, int w, int h, int sx, int sy, int dx, int dy, const JPlane& qp, int by, short* out, int b0 = 0, int b1 = -1) {
  const int W = w * 8, H = h * 8, ux = 4 * sx, uy = 4 * sy;
  const int ox = dx >= 0 ? dx / ux : -((-dx + ux - 1) / ux), oy = dy >= 0 ? dy / uy : -((-dy + uy - 1) / uy);
  i32 wx[4], wy[4];
  j_cubic(dx - ox * ux, ux, wx), j_cubic(dy - oy * uy, uy, wy);
  const i16* r[11];
  for (int k = 0; k < 11; k++) r[k] = row((int)q_clamp<i64>((i64)by * 8 + oy - 1 + k, 0, H - 1));
  for (int bx = b0; bx < (b1 < 0 ? w : b1); bx++) {
    // across, then down (|pixels| < 2^15, the weights' sizes sum below
    // 2^13: |hz| < 2^28, |s| < 2^41; a block whose 11 columns are all in
    // the plane read straight)
    i32 hz[11][8];
    const i64 x0 = (i64)bx * 8 + ox - 1;
    if (x0 >= 0 && x0 + 10 < W)
      for (int k = 0; k < 11; k++) {
        const i16* rk = r[k] + x0;
        for (int x = 0; x < 8; x++) hz[k][x] = wx[0] * rk[x] + wx[1] * rk[x + 1] + wx[2] * rk[x + 2] + wx[3] * rk[x + 3];
      }
    else {
      sz xc[11];
      for (int k = 0; k < 11; k++) xc[k] = (sz)q_clamp<i64>(x0 + k, 0, W - 1);
      for (int k = 0; k < 11; k++)
        for (int x = 0; x < 8; x++)
          hz[k][x] = wx[0] * r[k][xc[x]] + wx[1] * r[k][xc[x + 1]] + wx[2] * r[k][xc[x + 2]] + wx[3] * r[k][xc[x + 3]];
    }
    i32 b[64];
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++) {
        const i64 s = (i64)wy[0] * hz[y][x] + (i64)wy[1] * hz[y + 1][x] + (i64)wy[2] * hz[y + 2][x] + (i64)wy[3] * hz[y + 3][x];
        b[y * 8 + x] = (i32)((s + ((i64)1 << 23)) >> 24);
      }
    i64 o[64];
    j_fdct(b, o);
    j_quantize(o, qp, out + (sz)bx * 64);
  }
}
// version 9: Lanczos-3's kernel, sinc(t) sinc(t/3) at t = i/64, times 2^14
static const i16 pj_lanczos3[193] = {
  16384, 16377, 16355, 16318, 16267, 16202, 16122, 16028, 15921, 15799, 15664, 15515, 15354, 15179, 14993, 14794,
  14583, 14361, 14128, 13884, 13630, 13366, 13093, 12811, 12521, 12223, 11917, 11605, 11287, 10962, 10633, 10299,
  9960, 9618, 9273, 8926, 8576, 8226, 7874, 7522, 7170, 6819, 6470, 6122, 5776, 5434, 5094, 4758,
  4427, 4100, 3778, 3462, 3151, 2847, 2549, 2258, 1975, 1699, 1431, 1171, 919, 676, 442, 216,
  0, -207, -405, -593, -772, -941, -1101, -1251, -1391, -1522, -1643, -1755, -1858, -1951, -2035, -2111,
  -2177, -2235, -2284, -2325, -2358, -2383, -2400, -2410, -2413, -2409, -2398, -2381, -2359, -2330, -2296, -2257,
  -2213, -2165, -2113, -2056, -1996, -1933, -1867, -1799, -1728, -1654, -1580, -1504, -1426, -1348, -1269, -1190,
  -1111, -1032, -953, -875, -798, -721, -646, -573, -501, -431, -362, -296, -232, -170, -111, -54,
  0, 52, 100, 147, 190, 230, 268, 303, 335, 364, 390, 414, 435, 453, 468, 481,
  492, 500, 506, 509, 511, 510, 507, 503, 497, 489, 479, 469, 457, 444, 429, 414,
  398, 382, 365, 347, 329, 311, 292, 274, 256, 237, 219, 202, 184, 167, 151, 136,
  121, 106, 93, 80, 68, 57, 47, 38, 30, 23, 17, 12, 7, 4, 2, 0, 0};
// the resampling kernels (version 9, kCtlKern): 0 box, 1 triangle, 2 cubic
// (Keys, a = -1/2), 3 Lanczos-3; their supports, and a kernel's value at
// t = T/2^16, times 2^14
static const int pj_kern_r[4] = {1, 1, 2, 3};
static i64 j_kern(int k, i64 T) {
  const i64 A = T < 0 ? -T : T;
  if (k == 0) return T >= -32768 && T < 32768 ? 16384 : 0;
  if (A >= ((i64)pj_kern_r[k] << 16)) return 0;
  if (k == 1) return (65536 - A) >> 2;
  if (k == 2) {
    const i64 a2 = A * A >> 16, a3 = a2 * A >> 16;
    const i64 v = A < 65536 ? (3 * a3 - 5 * a2) / 2 + 65536 : (-a3 + 5 * a2) / 2 - 4 * A + 131072;
    return v >> 2;
  }
  const i64 i = A >> 10, f = A & 1023;  // (in 1/64)
  return pj_lanczos3[i] + ((pj_lanczos3[i + 1] - pj_lanczos3[i]) * f >> 10);
}
// a plane's pixels reduced 2^s times, from a row of w blocks (the top-left
// (8 >> s)^2 coefficients' DCT of that size, its pixels times 8 >> s:
// as libjpeg's scaled decoding), into out (8 >> s rows of w (8 >> s))
static void j_row_reduced(const short* coef, const i32* q, int w, int s, i16* out) {
  static const i32 b4[4][4] = {{4096, 5352, 4096, 2217}, {4096, 2217, -4096, -5352}, {4096, -2217, -4096, 5352}, {4096, -5352, 4096, -2217}};
  static const i32 b2[2][2] = {{5793, 5793}, {5793, -5793}};
  const int k = 8 >> s;
  const sz W = (sz)w * k;
  for (int bx = 0; bx < w; bx++) {
    const short* c = coef + (sz)bx * 64;
    i64 F[16];
    for (int v = 0; v < k; v++)
      for (int u = 0; u < k; u++) F[v * k + u] = (i64)c[v * 8 + u] * q[v * 8 + u];
    for (int y = 0; y < k; y++)
      for (int x = 0; x < k; x++) {
        i64 a = 0;
        if (k == 1) a = F[0] << 26;
        for (int v = 0; v < k && k > 1; v++)
          for (int u = 0; u < k; u++) a += (i64)(k == 4 ? b4[y][v] * b4[x][u] : b2[y][v] * b2[x][u]) * F[v * k + u];
        // (in 1/8 pixels: k times the k x k DCT's, over 2^26)
        a *= k;
        out[(sz)y * W + (sz)bx * k + x] = (i16)q_clamp<i64>(j_div_round(a, (i64)1 << 26), -32768, 32767);
      }
  }
}
// version 49: pixel v (x8) through a tone curve: 17 knots' values y at
// lo + k 2^sh, linear between them (past them the first's or the last's)
static INLINE i32 j_tone(const i32* y, i32 lo, int sh, i32 v) {
  const i32 t = q_clamp<i32>(v - lo, 0, (16 << sh) - 1), k = t >> sh, f = t & ((1 << sh) - 1);
  return y[k] + (((y[k + 1] - y[k]) * f + (1 << (sh - 1))) >> sh);
}
// version 9: the blocks of a plane (w x h blocks, of real size rw x rh
// pixels) predicted from another plane's pixels px (pw x ph, reduced 2^s
// times: of real size kw x kh before), larger or smaller, resampled with
// kernel kern (as image libraries do: its support widened by how many
// times smaller the plane is; pixels past the real size as the last), each
// block the DCT of its pixels, quantized by q (rounded), clamped; a row of
// blocks at a time (row()), from the rows of px it takes, resampled across
// (in 1/2^4 of 1/8 pixels) into a ring of nr rows, then down. Version
// 58: rc, if given, the rectangle of px (in its real pixels, before the
// reduction: x, y, width, height) resampled to the plane, in place of the
// whole of it. Version 64: the pixels through a tone curve (tone()) before
// their DCT
struct JScaler {
  struct Span {
    int j0, n;
    i32* w;
  };
  const i16* px;
  int pw, w, h, W, nr, rb, re;
  const i32* q;
  Span *sx, *sy;
  i32 *wt, *hz;
  const i32* tny;  // (version 64: the curve's knots' values, null if none)
  int tlo, tsh;

  void Init() { sx = nullptr, wt = hz = nullptr, tny = nullptr; }
  void tone(const i32* y, int lo, int sh) { tny = y, tlo = lo, tsh = sh; }
  void Quit() {
    mem_free(hz), mem_free(wt), mem_free(sx);
    Init();
  }
  void open(const i16* px_, int pw_, int ph, int s, i64 kw, i64 kh, i64 rw, i64 rh, int w_, int h_, const i32* q_, int kern, const i64* rc = nullptr) {
    px = px_, pw = pw_, w = w_, h = h_, q = q_, W = w * 8;
    const int H = h * 8, R = pj_kern_r[kern];
    const int ew = (int)q_clamp<i64>((kw + (1 << s) - 1) >> s, 1, pw), eh = (int)q_clamp<i64>((kh + (1 << s) - 1) >> s, 1, ph);
    const i64 ox = rc ? rc[0] : 0, oy = rc ? rc[1] : 0;
    if (rc) kw = rc[2], kh = rc[3];
    // the weights of px's pixels along one direction for the m pixels of
    // the plane (k, n: the real sizes; lim px's pixels within the real
    // size), times 2^14 (summing to that), at most 64 of them
    auto taps = [&](i64 k, i64 n) {
      const i64 u = n << s, sup = k > u ? (R * k + u - 1) / u + 1 : R + 1;
      return (int)q_min<i64>(64, 2 * sup + 1);
    };
    const int tx = taps(kw, rw), ty = taps(kh, rh);
    sx = (Span*)mem_alloc(((sz)W + H) * sizeof(Span)), sy = sx + W;
    wt = (i32*)mem_alloc(((sz)W * tx + (sz)H * ty) * sizeof(i32));
    auto spans = [&](int m, i64 k, i64 n, int lim, Span* sp, i32* wp, i64 o) {
      const i64 u = n << s;  // (a point's place, times 2u, in px's pixels)
      const i64 sup = k > u ? (R * k + u - 1) / u + 1 : R + 1;  // (px's pixels each side, at most)
      i64 ws[64];
      for (int i = 0; i < m; i++) {
        const i64 ii = i < n ? i : n - 1, c2 = (2 * ii + 1) * k + 2 * n * o;  // its centre, times 2u
        i64 j0 = c2 / (2 * u) - sup, j1 = c2 / (2 * u) + sup;
        if (j0 < 0) j0 = 0;
        if (j1 > lim - 1) j1 = lim - 1;
        i64 tot = 0;
        int cnt = 0, jf = -1;
        for (i64 j = j0; j <= j1 && cnt < 64; j++) {
          // t: (j's centre - i's) over the support's scale
          const i64 d = (2 * j + 1) * u - c2;
          const i64 T = k > u ? d * 32768 / k : d * 32768 / u;
          const i64 v = j_kern(kern, T);
          if (!v && jf < 0) continue;
          if (jf < 0) jf = (int)j;
          ws[cnt++] = v, tot += v;
        }
        while (cnt > 1 && !ws[cnt - 1]) cnt--;
        if (jf < 0 || !tot) jf = (int)q_clamp<i64>(c2 / (2 * u), 0, lim - 1), cnt = 1, ws[0] = tot = 1;
        sp[i].j0 = jf, sp[i].n = cnt, sp[i].w = wp;
        i32 sum = 0, big = 0;
        for (int c = 0; c < cnt; c++) {
          wp[c] = (i32)j_div_round(ws[c] * 16384, tot), sum += wp[c];
          if (q_abs(wp[c]) > q_abs(wp[big])) big = c;
        }
        wp[big] += 16384 - sum;
        wp += cnt;
      }
    };
    spans(W, kw, rw, ew, sx, wt, ox), spans(H, kh, rh, eh, sy, wt + (sz)W * tx, oy);
    nr = 1;
    for (int by = 0; by < h; by++) {
      int lo, hi;
      rows(by, lo, hi);
      if (hi - lo + 1 > nr) nr = hi - lo + 1;
    }
    hz = (i32*)mem_alloc((sz)nr * W * sizeof(i32));
    rb = re = 0;  // (the rows of px in the ring)
  }
  // the rows of px that row by of blocks takes
  void rows(int by, int& lo, int& hi) const {
    lo = sy[by * 8].j0, hi = lo;
    for (int y = by * 8; y < by * 8 + 8; y++) lo = q_min(lo, sy[y].j0), hi = q_max(hi, sy[y].j0 + sy[y].n - 1);
  }
  // row by of blocks into out (w blocks)
  void row(int by, short* out) {
    pixels(by, [&](int bx, i32* b) {
      if (tny)
        for (int k = 0; k < 64; k++) b[k] = j_tone(tny, tlo, tsh, b[k]);
      i64 o[64];
      j_fdct(b, o);
      short* d = out + (sz)bx * 64;
      for (int k = 0; k < 64; k++) {
        const i32 v = (i32)q_clamp<i64>(o[k], -((i64)1 << 30), (i64)1 << 30), qq = q[k];
        d[k] = (short)q_clamp<i32>(v >= 0 ? (v + qq / 2) / qq : -((-v + qq / 2) / qq), -32767, 32767);
      }
    });
  }
  // row by of blocks' pixels (x8), each block's to f(bx, its 64)
  template <class F>
  void pixels(int by, F f) {
    int lo, hi;
    rows(by, lo, hi);
    if (lo < rb || lo > re) rb = re = lo;
    for (; re <= hi; re++) {
      const i16* r = px + (sz)re * pw;
      i32* o = hz + (sz)(re % nr) * W;
      for (int x = 0; x < W; x++) {
        i64 a = 0;
        for (int k = 0; k < sx[x].n; k++) a += (i64)sx[x].w[k] * r[sx[x].j0 + k];
        o[x] = (i32)q_clamp<i64>(j_div_round(a, 1 << 10), -((i64)1 << 30), (i64)1 << 30);
      }
    }
    if (re - nr > rb) rb = re - nr;
    for (int bx = 0; bx < w; bx++) {
      i32 b[64];
      for (int y = 0; y < 8; y++) {
        const Span& v = sy[by * 8 + y];
        i64 a[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        for (int k = 0; k < v.n; k++) {
          const i32* r = hz + (sz)((v.j0 + k) % nr) * W + bx * 8;
          const i64 m = v.w[k];
          for (int x = 0; x < 8; x++) a[x] += m * r[x];
        }
        for (int x = 0; x < 8; x++) b[y * 8 + x] = (i32)q_clamp<i64>(j_div_round(a[x], (i64)1 << 18), -((i64)1 << 20), (i64)1 << 20);
      }
      f(bx, b);
    }
  }
};

// compressing: the sum over a row of n pixels r of abs(16 r[x] - o[x]), o[x]
// old's between pixels u (the row) and d (the next) weighed, w00 u[x] +
// w01 u[x + 1] + w10 d[x] + w11 d[x + 1] (u and d of n + 1); in 32 bits (n
// at most 64, each under 2^21)
static INLINE i32 j_row_sad(const i16* r, const i16* u, const i16* d, int n, i32 w00, i32 w01, i32 w10, i32 w11) {
  i32 s = 0;
  int x = 0;
#ifdef PJPG_AVX2
  // (sixteen at a time: each pixel's pair with the next interleaved,
  // weighed by _mm256_madd_epi16; r's paired with 0, by 16)
  const __m256i wu = _mm256_set1_epi32((w01 << 16) | (u16)w00), wd = _mm256_set1_epi32((w11 << 16) | (u16)w10);
  const __m256i w16 = _mm256_set1_epi32(16), z = _mm256_setzero_si256();
  __m256i acc = z;
  for (; x + 16 <= n; x += 16) {
    const __m256i u0 = _mm256_loadu_si256((const __m256i*)(u + x)), u1 = _mm256_loadu_si256((const __m256i*)(u + x + 1));
    const __m256i d0 = _mm256_loadu_si256((const __m256i*)(d + x)), d1 = _mm256_loadu_si256((const __m256i*)(d + x + 1));
    const __m256i rr = _mm256_loadu_si256((const __m256i*)(r + x));
    const __m256i ol = _mm256_add_epi32(_mm256_madd_epi16(_mm256_unpacklo_epi16(u0, u1), wu), _mm256_madd_epi16(_mm256_unpacklo_epi16(d0, d1), wd));
    const __m256i oh = _mm256_add_epi32(_mm256_madd_epi16(_mm256_unpackhi_epi16(u0, u1), wu), _mm256_madd_epi16(_mm256_unpackhi_epi16(d0, d1), wd));
    const __m256i el = _mm256_abs_epi32(_mm256_sub_epi32(_mm256_madd_epi16(_mm256_unpacklo_epi16(rr, z), w16), ol));
    const __m256i eh = _mm256_abs_epi32(_mm256_sub_epi32(_mm256_madd_epi16(_mm256_unpackhi_epi16(rr, z), w16), oh));
    acc = _mm256_add_epi32(acc, _mm256_add_epi32(el, eh));
  }
  __m128i h = _mm_add_epi32(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
  if (x + 8 <= n) {
    const __m128i u0 = _mm_loadu_si128((const __m128i*)(u + x)), u1 = _mm_loadu_si128((const __m128i*)(u + x + 1));
    const __m128i d0 = _mm_loadu_si128((const __m128i*)(d + x)), d1 = _mm_loadu_si128((const __m128i*)(d + x + 1));
    const __m128i rr = _mm_loadu_si128((const __m128i*)(r + x)), z1 = _mm_setzero_si128();
    const __m128i wu1 = _mm256_castsi256_si128(wu), wd1 = _mm256_castsi256_si128(wd), w161 = _mm256_castsi256_si128(w16);
    const __m128i ol = _mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi16(u0, u1), wu1), _mm_madd_epi16(_mm_unpacklo_epi16(d0, d1), wd1));
    const __m128i oh = _mm_add_epi32(_mm_madd_epi16(_mm_unpackhi_epi16(u0, u1), wu1), _mm_madd_epi16(_mm_unpackhi_epi16(d0, d1), wd1));
    const __m128i el = _mm_abs_epi32(_mm_sub_epi32(_mm_madd_epi16(_mm_unpacklo_epi16(rr, z1), w161), ol));
    const __m128i eh = _mm_abs_epi32(_mm_sub_epi32(_mm_madd_epi16(_mm_unpackhi_epi16(rr, z1), w161), oh));
    h = _mm_add_epi32(h, _mm_add_epi32(el, eh));
    x += 8;
  }
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0x4E)), h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0xB1));
  s = _mm_cvtsi128_si32(h);
#endif
  for (; x < n; x++) s += q_abs(16 * (i32)r[x] - (w00 * u[x] + w01 * u[x + 1] + w10 * d[x] + w11 * d[x + 1]));
  return s;
}

// n keys sorted ascending (heapsort, in place)
static void j_sort64(u64* a, sz n) {
  auto down = [&](sz i, sz m) {
    for (;;) {
      sz c = 2 * i + 1;
      if (c >= m) return;
      if (c + 1 < m && a[c + 1] > a[c]) c++;
      if (a[i] >= a[c]) return;
      const u64 t = a[i];
      a[i] = a[c], a[c] = t, i = c;
    }
  };
  for (sz i = n / 2; i-- > 0;) down(i, n);
  for (sz m = n; m > 1; m--) {
    const u64 t = a[0];
    a[0] = a[m - 1], a[m - 1] = t;
    down(0, m - 1);
  }
}
// compressing: the motion (dx, dy) in quarter pixels by which pixels old
// (W x H) best match cur (old's at (x + dx/4, y + dy/4) cur's at (x, y)):
// the least mean absolute difference where they overlap, first of the
// 4x4 means within 32 pixels, and within 24 pixels of the 16x16 means'
// best within 256 (the better of the two), then within 3 pixels of that,
// then within 3/4 of that (of at most about 2^18 means and 2^20 pixels)
static void j_motion(const i16* cur, const i16* old, int W, int H, int& dx, int& dy) {
  const int w = W / 4, h = H / 4;
  int cs = 1, fs = 2;
  while ((i64)w * h > ((i64)cs * cs) << 18) cs *= 2;
  while ((i64)W * H > ((i64)fs * fs) << 20) fs *= 2;
  i32* a = (i32*)mem_alloc((sz)w * h * 2 * sizeof(i32));
  i32* b = a + (sz)w * h;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      i32 s = 0, t = 0;
      for (int k = 0; k < 16; k++) {
        sz i = (sz)(4 * y + k / 4) * W + 4 * x + k % 4;
        s += cur[i], t += old[i];
      }
      a[(sz)y * w + x] = s, b[(sz)y * w + x] = t;
    }
  // the mean absolute difference at (vx/4, vy/4) of images p, q (ww x hh,
  // every st-th pixel; q's between pixels weighed), times 2^16; -1 if
  // they overlap by less than half; lim (if not -1) once it is lim or
  // more (the sum, row by row, over the count of the pixels it takes)
  auto mad = [](const auto* p, const auto* q, int ww, int hh, int st, int vx, int vy, i64 lim) -> i64 {
    const int ix = vx >> 2, fx = vx & 3, iy = vy >> 2, fy = vy & 3;
    const int x0 = ix < 0 ? -ix : 0, x1 = ix + 1 > 0 ? ww - ix - 1 : ww, y0 = iy < 0 ? -iy : 0, y1 = iy + 1 > 0 ? hh - iy - 1 : hh;
    if (2 * (x1 - x0) < ww || 2 * (y1 - y0) < hh) return -1;
    const i64 nt = (i64)((y1 - y0 + st - 1) / st) * ((x1 - x0 + st - 1) / st);
    i64 s = 0, n = 0;
    for (int y = y0; y < y1; y += st) {
      const auto *r = p + (sz)y * ww, *u = q + (sz)(y + iy) * ww + ix, *v = u + ww;
      // (in 32 bits: the 16x16 means' sums are under 2^24, o and 16 r[x]
      // under 2^28; st 1: a loop the compiler vectorizes)
      auto d = [&](int x) -> u32 {
        const i32 o = ((i32)u[x] * (4 - fx) + (i32)u[x + 1] * fx) * (4 - fy) + ((i32)v[x] * (4 - fx) + (i32)v[x + 1] * fx) * fy;
        return q_abs(16 * (i32)r[x] - o);
      };
      int x = x0;
#ifdef PJPG_AVX2
      if constexpr (sizeof *p == 2 && sizeof *q == 2)
        if (st == 2) {
          // (pixels: eight at a time, from 16 of each row, their pairs'
          // weighted sums by _mm256_madd_epi16, the sums of |d| in 64 bits)
          const __m256i wx = _mm256_set1_epi32((fx << 16) | (4 - fx)), w16 = _mm256_set1_epi32(16);
          const __m256i wy0 = _mm256_set1_epi32(4 - fy), wy1 = _mm256_set1_epi32(fy);
          __m256i acc = _mm256_setzero_si256();
          for (; x + 16 <= x1; x += 16) {
            const __m256i hu = _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(u + x)), wx);
            const __m256i hv = _mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(v + x)), wx);
            const __m256i o = _mm256_add_epi32(_mm256_mullo_epi32(hu, wy0), _mm256_mullo_epi32(hv, wy1));
            const __m256i e = _mm256_abs_epi32(_mm256_sub_epi32(_mm256_madd_epi16(_mm256_loadu_si256((const __m256i*)(r + x)), w16), o));
            acc = _mm256_add_epi64(acc, _mm256_add_epi64(_mm256_cvtepu32_epi64(_mm256_castsi256_si128(e)), _mm256_cvtepu32_epi64(_mm256_extracti128_si256(e, 1))));
            n += 8;
          }
          const __m128i h = _mm_add_epi64(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
          s += h_lo64(h) + h_hi64(h);
        }
#endif
      if (st == 1) {
        n += x1 > x ? x1 - x : 0;
        // (at whole pixels o is 16 u[x]: the means' searches)
        if (!fx && !fy)
          for (; x < x1; x++) s += (u32)q_abs(16 * ((i32)r[x] - (i32)u[x]));
        else
          for (; x < x1; x++) s += d(x);
      } else
        for (; x < x1; x += st) s += d(x), n++;
      if (lim >= 0 && (s << 12) >= lim * nt) return lim;  // ((s << 12) / nt >= lim; both under 2^57)
    }
    return n ? (s << 12) / n : -1;
  };
  i64 best = -1;
  int cx = 0, cy = 0;
  for (int vy = -8; vy <= 8; vy++)
    for (int vx = -8; vx <= 8; vx++) {
      i64 m = mad(a, b, w, h, cs, 4 * vx, 4 * vy, best);
      if (m >= 0 && (best < 0 || m < best)) best = m, cx = vx, cy = vy;
    }
  // (the 16x16 means: a motion of more than 32 pixels, a burst's, a stereo
  // pair's, found within 256)
  const int w16 = w / 4, h16 = h / 4;
  if (w16 >= 8 && h16 >= 8) {
    int c16 = 1;
    while ((i64)w16 * h16 > ((i64)c16 * c16) << 16) c16 *= 2;
    i32* a16 = (i32*)mem_alloc((sz)w16 * h16 * 2 * sizeof(i32));
    i32* b16 = a16 + (sz)w16 * h16;
    for (int y = 0; y < h16; y++)
      for (int x = 0; x < w16; x++) {
        i32 s = 0, t = 0;
        for (int k = 0; k < 16; k++) {
          sz i = (sz)(4 * y + k / 4) * w + 4 * x + k % 4;
          s += a[i], t += b[i];
        }
        a16[(sz)y * w16 + x] = s, b16[(sz)y * w16 + x] = t;
      }
    i64 b6 = -1;
    int gx = 0, gy = 0;
    for (int vy = -16; vy <= 16; vy++)
      for (int vx = -16; vx <= 16; vx++) {
        i64 m = mad(a16, b16, w16, h16, c16, 4 * vx, 4 * vy, b6);
        if (m >= 0 && (b6 < 0 || m < b6)) b6 = m, gx = vx, gy = vy;
      }
    mem_free(a16);
    if (gx || gy)
      for (int vy = 4 * gy - 6; vy <= 4 * gy + 6; vy++)
        for (int vx = 4 * gx - 6; vx <= 4 * gx + 6; vx++) {
          i64 m = mad(a, b, w, h, cs, 4 * vx, 4 * vy, best);
          if (m >= 0 && (best < 0 || m < best)) best = m, cx = vx, cy = vy;
        }
  }
  mem_free(a);
  best = -1;
  int fx = 16 * cx, fy = 16 * cy;
  for (int vy = 16 * cy - 12; vy <= 16 * cy + 12; vy += 4)
    for (int vx = 16 * cx - 12; vx <= 16 * cx + 12; vx += 4) {
      i64 m = mad(cur, old, W, H, fs, vx, vy, best);
      if (m >= 0 && (best < 0 || m < best)) best = m, fx = vx, fy = vy;
    }
  cx = fx, cy = fy;
  for (int vy = cy - 3; vy <= cy + 3; vy++)
    for (int vx = cx - 3; vx <= cx + 3; vx++) {
      i64 m = mad(cur, old, W, H, fs, vx, vy, best);
      if (m >= 0 && m < best) best = m, fx = vx, fy = vy;
    }
  dx = fx, dy = fy;
}

static u64 j_blocks(int n, const JPlane* p) {
  u64 b = 0;
  for (int c = 0; c < n; c++) b += (u64)p[c].w * (u64)p[c].h;
  return b;
}

#ifndef PJ_CAPMIN
#define PJ_CAPMIN 10
#endif
#ifndef PJ_CAPD
#define PJ_CAPD 0
#endif
// a part continues an earlier one (JModel::stitch_pick()) if the pixels
// past its edge differ from its own by at most ST_T/4 times as much as its
// edge's from the next row's, and ST_E/32 more (each)
#ifndef ST_T
#define ST_T 8
#endif
#ifndef ST_E
#define ST_E 32
#endif
// a lossless image's model (JModel::code_ll_group()); -DLL_* set these for
// experiments (measured on crops of two CR2 and two DNG files, PLAN.md 16):
//   LL_PAR  a sample's class with its component, each a fit and errors of
//           its own: the row's parity and half (X >= Xh; version 4: of the
//           mosaic's row, whatever rows the samples are read in)
//   LL_FD   the fast fit's forgetting, A -= A >> 5 at each solve (the slow
//           one's LL_FD2B, below); LL_TWO 0: the fast one alone
//   LL_RIN  how many of the residuals around are inputs of the fits (7)
//   LL_ES   the coder's error scale: the blend's, the class's at this level
//           (nl) and the residuals around (la)
//   LL_WP   the blend's weights: 1 / error^6
//   LL_HB   0: the samples' range and the contexts' scale from the frame's
//           precision, not from the bits the samples use
// and, with the frame before as context (version 11; measured on frames of
// ultrasound, MR and made ones, PLAN.md 16):
//   LL_TLOC the predictions from it weighted by their class's error times
//           the frame's change around (eT) over the residuals' (+ 4 << lsh
//           each); 0: by the class's error alone
//   LL_TD2  the contexts' d2 the prediction W + T - TW's, not W + N - NW's
//   LL_TD3  d3 T's, not the median's
//   LL_T2   the frame before that one too (its sample an input of the fits,
//           and the two frames' mean a prediction)
//   LL_TK   the kept frame taken where the best of seven predictions in
//           each 8x8 block errs less than LL_TK/32 times the best of the
//           three that do not use it (ll_tmp_pick())
// and, with the other components' samples (version 35; measured on 67
// images of 3 components and 78 others, PLAN.md 16):
//   LL_ND   predictions on the difference from the component before
//           (L + the median of W - LW, N - LN, NW - LNW; L + the gradient
//           of those) and, in a mosaic of period 3, the one before that
//           (the sample two to the left: its median)
//   LL_NX   inputs of the fits from it: LNW, LNE, LWW less W
// and (version 36; measured on the same) the blend's prediction plus the
// mean of its errors in its context (CALIC's error feedback), where the
// context's errors with it have been less than without:
//   LL_BCK  the sum over the count plus 16 (a context seen seldom moves the
//           prediction little)
//   LL_BCC  an error added in at most +-32 (eighths: 4 sample values)
//   LL_BCL  the sum and the count halved when the count reaches 256
//   LL_BCG  the errors with and without it, each sum less 2^-5 of itself
// and (version 37; measured on the same) each prediction's error for the
// blend partly the mean of its errors at the six samples around (W, N, NW,
// NE, WW, NEE), its tracked error the rest:
//   LL_LW   that part in 64ths: in a camera's mosaic (period 2 or 4, not
//           near-lossless) 8 (LL_LWM), else 16; the parts in 256ths (the
//           mean's to the nearest, of the six errors' sum)
//   LL_LTR  the errors then tracked at the rate 2^-7 in a mosaic (LL_LTRM),
//           else 2^-4
// and (version 38; measured on the same) those errors at the samples of the
// components before at the pixel too, each as LL_LCW (2) of the samples
// around (the first LL_NP predictions'; not in a mosaic), a mosaic's above
// from its colour's row (y - 2), the predictions from the kept frame
// weighted (LL_TLOC) from that error rather than the class's, and the slow
// fit's forgetting LL_FD2B (8)
// and (version 39; measured on the same) two predictions more, from fits of
// the predictions before them (their differences from W; a stacking), fast
// and slow, at the class:
//   LL_SFD  the fast one's forgetting, A -= A >> 4 at each solve; LL_SFD2
//           the slow one's (7)
//   LL_SFS  both solved at every 4th batch of samples (JOLS_INTERVAL), not
//           each (the forgetting per solve so 4 times as much)
//   LL_SGS  the blend without those two taken where it has erred less, by
//           class and activity: the errors' sums each less 2^-10 of itself
#ifndef LL_PAR
#define LL_PAR (y & 1) | (X >= Xh) << 1
#endif
#ifndef LL_FD
#define LL_FD 5
#endif
#ifndef LL_ES
#define LL_ES (2 * econf + nl + la) / 4
#endif
// LL_MMK0, LL_MMK1 (version 106): the match model's table, 2^k entries:
// k the bits of the group's count of samples, LL_MMK0 to LL_MMK1
#ifndef LL_MMK0
#define LL_MMK0 12
#endif
#ifndef LL_MMK1
#define LL_MMK1 20
#endif
#ifndef LL_RIN
#define LL_RIN 7
#endif
#ifndef LL_TWO
#define LL_TWO 1
#endif
#ifndef LL_WP
#define LL_WP 6
#endif
#ifndef LL_HB
#define LL_HB 1
#endif
#ifndef LL_KB
#define LL_KB 2  // LL_PAR's bits
#endif
#ifndef LL_TLOC
#define LL_TLOC 4
#endif
#ifndef LL_ND
#define LL_ND 3
#endif
#ifndef LL_NX
#define LL_NX 3
#endif
#ifndef LL_TD2
#define LL_TD2 1
#endif
#ifndef LL_T2
#define LL_T2 1
#endif
#ifndef LL_TK
#define LL_TK 31  // (in 32nds)
#endif
#ifndef LL_TD3
#define LL_TD3 1
#endif
#ifndef LL_BCK
#define LL_BCK 16
#endif
#ifndef LL_BCC
#define LL_BCC 32
#endif
#ifndef LL_BCL
#define LL_BCL 256
#endif
#ifndef LL_BCG
#define LL_BCG 5
#endif
#ifndef LL_LWM
#define LL_LWM 8
#endif
#ifndef LL_LW
#define LL_LW 16
#endif
#ifndef LL_LTRM
#define LL_LTRM 7
#endif
#ifndef LL_LTR
#define LL_LTR 4
#endif
#ifndef LL_LCW
#define LL_LCW 2
#endif
#ifndef LL_FD2B
#define LL_FD2B 8
#endif
#ifndef LL_SFD
#define LL_SFD 4
#endif
#ifndef LL_SFD2
#define LL_SFD2 7
#endif
#ifndef LL_SFS
#define LL_SFS 4
#endif
#ifndef LL_SGS
#define LL_SGS 10
#endif
// (LL_NFT, LL_NPT: with the frame before as context, version 11, the fits'
// inputs from it and the predictions from it)
// (LL_NPX: version 39's, the fits')
enum { LL_NP = 12, LL_NF = 13 + LL_RIN, LL_NK = 4 << LL_KB, LL_NFT = 8, LL_NPT = 6, LL_NPX = 2 };
static_assert(LL_SFS >= 1 && LL_SGS >= 1 && LL_SGS <= 12, "version 39's fits");
static_assert((int)LL_NF + LL_NFT + LL_NX <= (int)JF_MAX && LL_RIN <= 7 && LL_ND >= 2 && LL_ND <= 3 && LL_NX <= 3,
              "the lossless fits' inputs");
// (version 36) 2^22 / (n + LL_BCK) rounded up: code_ll_group()'s correction,
// a context's sum over its count n plus LL_BCK (truncated), as a product
// (exact for every |sum| < 2^13 and divisor 16 to 271, tried in full)
static_assert(LL_BCK >= 16 && LL_BCK + LL_BCL <= 272 && LL_BCC * (LL_BCL - 1) < 8192, "the correction's reciprocals");
struct LlBcRcp {
  u32 t[LL_BCL];
  constexpr LlBcRcp() : t() {
    for (int n = 0; n < LL_BCL; n++) t[n] = ((1u << 22) + (u32)(n + LL_BCK) - 1) / (u32)(n + LL_BCK);
  }
};
static constexpr LlBcRcp ll_bc_rcp{};
// 2^32 / (256 + i): the weights of code_ll_group()'s blend without a division each
struct LlRcp {
  u32 t[256];
  constexpr LlRcp() : t() {
    for (int i = 0; i < 256; i++) t[i] = (u32)(((u64)1 << 32) / (u64)(256 + i));
  }
};
static constexpr LlRcp ll_rcp{};
// the blend's weight of a prediction whose error is r/256 of the least
// error's (r 256 at least): 2^40 / (r / 256)^LL_WP, to 9 bits, 1 at least
// (r capped where its power would pass 2^62)
static INLINE i64 ll_weight(u32 r) {
  constexpr u32 cap = LL_WP <= 4 ? 1u << 14 : 1u << (62 / LL_WP);
  u64 q = r < cap ? r : cap, x = q;
  for (int i = 1; i < LL_WP; i++) q *= x;
  const int s = 63 - __builtin_clzll(q);
  const u32 m = (u32)(q >> (s - 8));
  const i64 t = ll_rcp.t[m - 256];
  const int d = s - 8 * LL_WP;  // 0 at least
  const i64 w = d <= 16 ? t << (16 - d) : d - 16 < 40 ? t >> (d - 16) : 0;
  return w ? w : 1;
}
// (version 101) -b: a large part coded in two bands, each beside the other
// (JModel::band_planes(); the archive's level flag kLevelBands)
static bool pj_bands = false;
// (version 86) a table of the match model (JModel's mt_): keys (32 bits,
// not 0) to a block of the plane (its index + 1), the last one put (put():
// whether the key is new). Open addressing, doubled where three quarters
// full, up to kMax entries (64 MB), where it takes no new key past three
// quarters
struct JMtTab {
  static const sz kMin = 4096, kMax = (sz)1 << 23;
  u64* t;
  sz cap, fill;
  void Init() { t = nullptr, cap = fill = 0; }
  void Quit() { free(t), Init(); }
  // (for about n keys)
  void open(sz n) {
    Quit();
    sz c = kMin;
    while (c < n && c < kMax) c *= 2;
    t = (u64*)calloc(c, sizeof(u64));
    if (!t) err_raise("out of memory: the match model's tables");
    cap = c;
    tc_made(t, c * sizeof(u64), true);  // (a slot is read before it is written)
  }
  u32 find(u32 k) const {
    for (sz i = (sz)k & (cap - 1);; i = (i + 1) & (cap - 1)) {
      const u64 e = t[i];
      if (!e) return 0;
      if ((u32)(e >> 32) == k) return (u32)e;
    }
  }
  bool put(u32 k, u32 b1) {
    sz i = (sz)k & (cap - 1);
    for (; t[i]; i = (i + 1) & (cap - 1))
      if ((u32)(t[i] >> 32) == k) {
        t[i] = (u64)k << 32 | b1;
        return false;
      }
    if (4 * (fill + 1) > 3 * cap) {
      if (cap >= kMax) return true;
      grow();
      for (i = (sz)k & (cap - 1); t[i]; i = (i + 1) & (cap - 1)) {
      }
    }
    t[i] = (u64)k << 32 | b1, fill++;
    return true;
  }
  void grow() {
    const sz c = cap * 2;
    u64* n = (u64*)calloc(c, sizeof(u64));
    if (!n) err_raise("out of memory: the match model's tables");
    tc_made(n, c * sizeof(u64), true);
    for (sz j = 0; j < cap; j++)
      if (t[j]) {
        sz i = (sz)(t[j] >> 32) & (c - 1);
        while (n[i]) i = (i + 1) & (c - 1);
        n[i] = t[j];
      }
    free(t), t = n, cap = c;
  }
};
// (version 117) a state's trials' choices, n of them at p (JModel::vcl_)
struct JVcList {
  const u8* p;
  u32 n;
};
template <int f_DEC, class LV>
struct JModel : Model<f_DEC, LV> {
  static constexpr int ENC = f_DEC == 0;
  typedef Model<f_DEC, LV> M;
  // --- what the model keeps from part to part
  jfeats lsf[2 * 49], elsf[2 * 2 * 8];
  jols ls[2 * 49];       // the interior fits (class, position)
  jols els[2 * 2 * 8];   // the edge fits (class, edge, position)
  jols dls[2];           // the DC fits (class)
  i32 ls_err[2 * 49];
  i32 edge_err[3 * 2 * 8][8];
  i32 dc_err[2][6];
  i32 dc_err8[2][8];  // version 51: those of dc_err's six and the two boundary medians (code_block())
  // version 8 (tmp_open()): the fits of a part that takes a kept part's
  // blocks as context, each with that block's coefficient as one more
  // input, made at the first; the DC's predictions' errors, the kept
  // block's DC among them; the part kept, its planes as coded
  jfeats tlsf[2 * 49], telsf[2 * 2 * 8];
  jols tls[2 * 49], tels[2 * 2 * 8], tdls[2];
  i32 tdc_err[2][7];
  bool tm_on;
  int kp_nc;
  short* kp[4];
  int kp_w[4], kp_h[4], kp_sx[4], kp_sy[4];
  i32 kp_q[4][64];
  // version 9: kp_mode 1 kp the kept part's coefficients, 2 its pixels
  // reduced 2^kp_s times (kp_pw x kp_ph each; the planes' real sizes kp_rw
  // x kp_rh); scl the planes' predictions from them while a part is coded
  // (sc_on; tmp_row()); cur_rw, cur_rh this part's planes' real sizes;
  // keep_s the reduction the part coded is kept with
  int kp_mode, kp_s, keep_s;
  // version 19: whether the kept part is in a transposed part's layout
  // (kept_orient())
  bool kp_tr;
  int kp_pw[4], kp_ph[4];
  i64 kp_rw[4], kp_rh[4], cur_rw[4], cur_rh[4];
  // version 55: per plane the blocks of an iMCU (ux, uy: the component's
  // sampling factors; one block if it is the only one) and of the whole
  // iMCUs (cw, ch, jpegtran's: past them a partial iMCU), this part's and
  // the kept part's (kt_apply())
  int cur_ux[4], cur_uy[4], cur_cw[4], cur_ch[4], kp_ux[4], kp_uy[4], kp_cw[4], kp_ch[4];
  // version 102: the kept part as it was before an image's nested images
  // (kp_hold()), its buffers too, given back before each but the first
  // (kp_back()) and after them (kp_unhold())
  struct KpHeld {
    int nc, mode, s, keep_s;
    bool tr;
    short* p[4];
    int w[4], h[4], sx[4], sy[4], pw[4], ph[4], ux[4], uy[4], cw[4], ch[4];
    i64 rw[4], rh[4];
    i32 q[4][64];
  } kph_;
  bool kph_on_;
  bool kp_v102_;  // decompressing: an archive of version 102 or later (kp_by())
  bool ks_v112_;  // decompressing: an archive of version 112 or later (ks_open(true))
  bool kb_v103_;  // decompressing: an archive of version 103 or later (kCtlKb)
  bool ll_v105_;  // decompressing: an archive of version 105 or later (kCtlLlOff)
  bool ll_v106_;  // decompressing: an archive of version 106 or later (code_ll_group()'s match model)
  bool ll_v107_;  // decompressing: an archive of version 107 or later (kCtlLlMap)
  JScaler scl[4];
  bool sc_on;
  // version 58: the rectangle of the kept part's pixels resampled to this
  // part (ks_open(); x, y, width, height in its luma's real pixels)
  bool ks_on;
  i64 ks_r[4];
  // compressing (PjCoro::ref_find()): where an earlier image made the kept
  // part is one this part's picture is a crop of, at its scale or resized
  // smaller, the place and sides its thumbnail found (ks_hint[0], [1] and
  // [4], [5], in the kept part's luma's real pixels) for a part of
  // ks_hint[2] x ks_hint[3] luma pixels: ks_pick() looks around them too
  bool ks_hint_on;
  i64 ks_hint[6];
  // the kept part moved, while a part is coded (tmp_row()): the motion; per
  // plane, its pixels' block rows kb at slot kb % mvn (mvtag kb), and the
  // row of blocks predicted
  int mv_dx, mv_dy;
  i16* mvpx[4];
  int mvn[4];
  int* mvtag[4];
  short* mvrow[4];
  i64 gcfl[4][4];
  u64 nblocks;  // blocks coded (the mixers' rate)
  int capb;     // the tables' rows: at most 2^capb (jv_fam::cap())
  // the set each value family takes in this plane (version 15, vpair(): 0
  // ac, ed, dc; 1 its other set, ah, eh, dh), and of each, bit k, whether
  // the set it does not take runs too (the plane's trial, a sequence's
  // frame: version 117, decompressing a trial, only where it codes later)
  int vs_[3];
  u8 vt_;
  // (version 117) the trials' choices (code_plane(); the archive's, after
  // its first six bytes: PjCoro::vc_out(), vc_in()). Compressing, this
  // state's trials' entries in order (vcp_, vcn_ of them, room for vcr_):
  // bits 0 to 2 the sets the trial took (vs_), 3 whether its index keeps
  // them (vdec_), 4 to 6 whether each family's other set codes after it in
  // this state (vc_need(): the entries before vcu_[k]). Decompressing, this
  // state's (vcq_, vcn_ of them, vci_ read), and the lists of the states it
  // makes (vcl_: its chroma state's, then the second band's and that one's
  // chroma state's, then (version 125) its Cr state's, then (version 137)
  // its third and fourth bands'); vc117_ an archive of version 117 or later (an older
  // one's trials run both sets, and choose by their bits, as compressing)
  u8* vcp_;
  const u8* vcq_;
  u32 vcn_, vcr_, vci_;
  u32 vcu_[3];
  JVcList vcl_[6];
  bool vc117_;
  // (version 120) the fits' directional prediction (j_dir_pred(): their
  // inputs' sources 9 and 10): an archive of version 120 or later
  bool dp_v120_;
  // (version 121) the chroma fits' input of the luma's coefficient by the
  // scale of the blocks around (source 11), the scales of the predictions
  // from luma and the first chroma from four blocks, and the chroma DC
  // fit's inputs of DC differences by them: an archive of version 121 or
  // later
  bool cs_v121_;
  // (version 122) a chroma block's directional prediction by the gradients
  // of the luma's pixels inside it too: an archive of version 122 or later
  bool dl_v122_;
  // (version 123) the edges' blends under the constraint across the block's
  // corner (jc_init()): an archive of version 123 or later; the
  // constraint's noise as a multiple of the blends' variances, 2^-16, by
  // plane class
  bool cc_v123_;
  i32 cc_rho[3];
  // (version 124) the directional prediction among an edge coefficient's
  // blended predictions: an archive of version 124 or later
  bool dr_v124_;
  // (version 141) a luma block's DC predictions held inside the range its
  // AC leaves the pixels (code_block()'s section 4): an archive of version
  // 141 or later
  bool dc_v141_;
  // (version 125) a split part's planes after the first chroma (Cr) coded
  // by a third state (split_planes()): an archive of version 125 or later
  bool cr_v125_;
  // (version 128) a part that takes the kept part's blocks as context moved
  // (mv_dx, mv_dy or lm_on) split all the same (code_planes()): an archive
  // of version 128 or later
  bool mo_v128_;
  // (version 129) the 7x7 count's contexts of how many the fits expect
  // nonzero (npr, spr) from the first kNpr129 interior fits' sums alone,
  // the others' made where their values are coded (code_block()): an
  // archive of version 129 or later
  bool np_v129_;
  static constexpr int kNpr129 = 12;
  // (version 132) a state's edge fits (els) solved at every fourth batch
  // of samples, not each, once it has coded kFs132 blocks (code_plane(), at
  // a row's start): an archive of version 132 or later
  bool fs_v132_;
  static constexpr u64 kFs132 = (u64)1 << 13;
  // (version 133) from there the edge fits solved at every eighth batch
  // and the interior fits (ls) at every second, each forgetting twice as
  // much at a solve (fits_dec() less 1: as many samples remembered as at
  // version 132's fourth and at every batch): an archive of version 133 or
  // later
  bool fs_v133_;
  // each plane index's sets, as its first trial chose them (-1: none yet);
  // later planes of that index take them without a trial (one after the
  // first would be unfair: the other set has learnt only the first trial's
  // rows, so on an image that repeats them it would seem far better and then
  // code the rest unlearnt; of a damaged file with an image twice, 1 % lost)
  signed char vdec_[4][3];
  // version 17: each plane index's planes of a sequence coded in both sets
  // (at most kVsN), and whether the part takes the kept part's blocks as
  // context (tmp_open(): the frame after the one before)
  int vsq_[4];
  bool tcon_;
  bool tm_sq;  // the kept part's quantization this part's (version 49: else its pixels requantized)
  // version 49: the kept part's pixels through a tone curve (tn_on), each
  // component's 17 knots at tn_lo + k 2^tn_sh, their values tn_y (x8
  // pixels), offsets from the line through the knots in units of 2^tn_su;
  // compressing, tn_pk whether to and tn_o the offsets (tmp_pick())
  bool tn_on, tn_pk;
  // version 50: the kept part moved tile by tile (lm_on): tiles of lm_t x
  // lm_t luma pixels (8 to 64; compressing, 16), lm_nx by lm_ny, each's
  // motion lm_v (x, y; quarter luma pixels, as the part's); compressing,
  // lm_pk whether to
  bool lm_on, lm_pk;
  static const int kLmN = 152;
  u16 lmc[kLmN][2];  // (the field's bits' counters, lm_bit())
  int lm_t, lm_nx, lm_ny;
  i16* lm_v;
  int ji_prec;
  int tn_lo, tn_sh, tn_su;
  i32 tn_y[4][17], tn_o[4][17];
  void tn_init(int prec) { tn_lo = -(1 << (prec + 2)), tn_sh = prec - 1, tn_su = prec - 6; }
  INLINE i32 tn_map(const i32* y, i32 v) const { return j_tone(y, tn_lo, tn_sh, v); }
  void tn_set(int c) {
    for (int k = 0; k < 17; k++) tn_y[c][k] = q_clamp<i32>(tn_lo + (k << tn_sh) + (tn_o[c][k] << tn_su), -32768, 32767);
  }
  // the curve's knots' offsets, of n components (the first, then each from
  // the one before: 2v, or -2v - 1 if negative; ctl(kCtlToneV))
  void tn_code(int n) {
    for (int c = 0; c < n; c++) {
      i64 o = 0;
      for (int k = 0; k < 17; k++) {
        const i64 d = ENC ? (i64)tn_o[c][k] - o : 0;
        const i64 z = this->ctl(kCtlToneV, d >= 0 ? 2 * d : -2 * d - 1);
        o += z & 1 ? -(z >> 1) - 1 : z >> 1;
        if (z < 0 || o < -512 || o > 512) err_raise("corrupt stream: a part's tone curve");
        tn_o[c][k] = (i32)o;
      }
      tn_set(c);
    }
  }
  // version 50: the tiles (over the luma's blocks); a block's tile column
  void lm_dim() {
    lm_nx = (int)(((i64)pl[0].w * 8 * pl[0].sx + lm_t - 1) / lm_t), lm_ny = (int)(((i64)pl[0].h * 8 * pl[0].sy + lm_t - 1) / lm_t);
  }
  int lm_tx(const JPlane& p, int bx) const { return (int)q_min<i64>((i64)8 * bx * p.sx / lm_t, lm_nx - 1); }
  int lm_ty(const JPlane& p, int by) const { return (int)q_min<i64>((i64)8 * by * p.sy / lm_t, lm_ny - 1); }
  // a tile's motion predicted: the median of its left, above and
  // above-right neighbours' (above-left at the last column), each
  // missing one the left's or the above's, (gx, gy) the first tile's
  // (sp: the neighbours' spread, x and y: |left - above| + |above -
  // above-right|)
  void lm_pred(int tx, int ty, int gx, int gy, int& px, int& py, int* sp = nullptr) const {
    auto at = [&](int x, int y) { return lm_v + 2 * ((sz)y * lm_nx + x); };
    if (sp) sp[0] = sp[1] = 0;
    if (!ty) {
      if (tx) px = at(tx - 1, 0)[0], py = at(tx - 1, 0)[1];
      else px = gx, py = gy;
      return;
    }
    const i16 *b = at(tx, ty - 1), *a = tx ? at(tx - 1, ty) : b, *c = tx + 1 < lm_nx ? at(tx + 1, ty - 1) : tx ? at(tx - 1, ty - 1) : b;
    auto med = [](int u, int v, int w) { return q_max(q_min(u, v), q_min(q_max(u, v), w)); };
    px = med(a[0], b[0], c[0]), py = med(a[1], b[1], c[1]);
    if (sp)
      for (int k = 0; k < 2; k++) sp[k] = q_abs(a[k] - b[k]) + q_abs(b[k] - c[k]);
  }
  // a bit of the field in context k: coded, learnt (two counters, fast
  // and slow, their mean)
  int lm_bit(int k, int b) {
    u16* c = lmc[k];
    const u32 p1 = ((u32)c[0] + c[1]) >> 1;
    const u32 f = q_clamp<u32>((65536 - p1) >> 1, 64, 32704);
    uint bb = (uint)b;
    if (!f_DEC && this->tc_verbose) {
      const u32 p12 = f >> 3;
      this->tc_bits[STG_CTL] += pj_cost12[b ? 4096 - p12 : p12];
    }
    this->rc_Process(f, bb);
    if (bb)
      c[0] = (u16)(c[0] + ((65535 - c[0]) >> 4)), c[1] = (u16)(c[1] + ((65535 - c[1]) >> 7));
    else
      c[0] = (u16)(c[0] - (c[0] >> 4)), c[1] = (u16)(c[1] - (c[1] >> 7));
    return (int)bb;
  }
  // row by of plane p's blocks predicted by the kept part (its pixels
  // row(y), as j_moved_row()'s; its blocks kc) moved tile by tile: a run
  // of blocks of one motion together, (0, 0) the kept blocks themselves
  // if cp
  template <class R>
  void lm_row(R row, const JPlane& p, const short* kc, int by, short* out, bool cp) const {
    const i16* t = lm_v + 2 * (sz)lm_ty(p, by) * lm_nx;
    for (int bx = 0; bx < p.w;) {
      const i16* v = t + 2 * lm_tx(p, bx);
      int b1 = bx + 1;
      while (b1 < p.w && t[2 * lm_tx(p, b1)] == v[0] && t[2 * lm_tx(p, b1) + 1] == v[1]) b1++;
      if (!v[0] && !v[1] && cp) memcpy(out + (sz)bx * 64, kc + ((sz)by * p.w + bx) * 64, (sz)(b1 - bx) * 64 * sizeof(short));
      else j_moved_row(row, p.w, p.h, p.sx, p.sy, v[0], v[1], p, by, out, bx, b1);
      bx = b1;
    }
  }
  // compressing: the offsets (tn_o[c]) of the curve that takes pixels of old
  // (at x + ox, y + oy) to those of cur (at x, y), every 2nd row and column
  // where both are: least squares, each pixel weighing on the knots either
  // side of it by its distance (in 1/128), and the slopes between knots
  // pulled to 1 (by about 4 pixels' weight: a knot no pixel reaches carries
  // its neighbours' offset); Gauss-Seidel, from the line. Returns whether
  // the curve takes old nearer cur (the sum of the absolute differences
  // below 0.9 of theirs as they are)
  static i64 tn_bits(i32 v) { return v ? 32 - __builtin_clz(q_abs(v)) : 0; }
  bool tn_fit(const JPlane& P, const i16* cur, const i16* old, int W, int H, int ox, int oy, int c, i64* r = nullptr, const u8* bad = nullptr) {
    // (a block before the cut, and not one bad marks)
    auto live = [&](int x, int y) { return (!P.cut_on || !P.cut_dc || P.cut_mcu(x >> 3, y >> 3) < P.cut_k) && (!bad || !bad[(sz)(y >> 3) * (W >> 3) + (x >> 3)]) && !P.gap_dead(x >> 3, y >> 3); };
    return tn_fit_px(live, cur, old, W, H, ox, oy, c, r);
  }
  // (of the pixels live(x, y) takes)
  template <class L>
  bool tn_fit_px(L live, const i16* cur, const i16* old, int W, int H, int ox, int oy, int c, i64* r) {
    i64 m0[17] = {}, m1[17] = {}, b[17] = {};  // (m0 the diagonal, m1 the one right of it)
    const int ds = tn_sh - 7, D = 1 << tn_sh;
    const int y0 = q_max(0, -oy), y1 = q_min(H, H - oy), x0 = q_max(0, -ox), x1 = q_min(W, W - ox);
    for (int y = y0; y < y1; y += 2)
      for (int x = x0; x < x1; x += 2) {
        if (!live(x, y)) continue;
        const i32 u = old[(sz)(y + oy) * W + x + ox], v = cur[(sz)y * W + x];
        const i32 t = q_clamp<i32>(u - tn_lo, 0, 16 * D - 1), k = t >> tn_sh, f = (t & (D - 1)) >> ds, g = 128 - f;
        m0[k] += g * g, m0[k + 1] += f * f, m1[k] += g * f, b[k] += (i64)g * v * 128, b[k + 1] += (i64)f * v * 128;
      }
    const i64 lam = 4 * 128 * 128;
    i64 a[17], e[17], h[17], y[17];  // (a the diagonal, e left of it, h right of it)
    for (int k = 0; k < 17; k++) {
      const i64 x = tn_lo + ((i64)k << tn_sh);
      a[k] = m0[k] + (k > 0) * lam + (k < 16) * lam, h[k] = k < 16 ? m1[k] - lam : 0, e[k] = k ? m1[k - 1] - lam : 0;
      b[k] += (k < 16 ? -lam * D : 0) + (k > 0 ? lam * D : 0);
      y[k] = x;
    }
    for (int it = 0; it < 400; it++)
      for (int k = 0; k < 17; k++) {
        const i64 r = b[k] - (k ? e[k] * y[k - 1] : 0) - (k < 16 ? h[k] * y[k + 1] : 0);
        y[k] = j_div_round(r, a[k]);
      }
    const i64 lim = (i64)32 * 16;
    for (int k = 0; k < 17; k++) tn_o[c][k] = (i32)q_clamp<i64>(j_div_round(y[k] - tn_lo - ((i64)k << tn_sh), (i64)1 << tn_su), -lim, lim);
    tn_set(c);
    i64 s0 = 0, s1 = 0, n = 0;
    for (int y = y0; y < y1; y += 2)
      for (int x = x0; x < x1; x += 2) {
        if (!live(x, y)) continue;
        const i32 u = old[(sz)(y + oy) * W + x + ox], v = cur[(sz)y * W + x];
        s0 += q_abs(v - u), s1 += q_abs(v - tn_map(tn_y[c], u)), n++;
      }
    if (r) r[0] = s1, r[1] = n;
    return 10 * s1 < 9 * s0;
  }
  // compressing: the sum of the absolute differences (r[0]) over n (r[1])
  // pixels of cur from those of old at x + ox, y + oy as they are, as
  // tn_fit()'s second sum
  static void tn_err(const JPlane& P, const i16* cur, const i16* old, int W, int H, int ox, int oy, i64* r, const u8* bad = nullptr) {
    auto live = [&](int x, int y) { return (!P.cut_on || !P.cut_dc || P.cut_mcu(x >> 3, y >> 3) < P.cut_k) && (!bad || !bad[(sz)(y >> 3) * (W >> 3) + (x >> 3)]) && !P.gap_dead(x >> 3, y >> 3); };
    const int y0 = q_max(0, -oy), y1 = q_min(H, H - oy), x0 = q_max(0, -ox), x1 = q_min(W, W - ox);
    i64 s = 0, n = 0;
    for (int y = y0; y < y1; y += 2)
      for (int x = x0; x < x1; x += 2)
        if (live(x, y)) s += q_abs((i32)cur[(sz)y * W + x] - old[(sz)(y + oy) * W + x + ox]), n++;
    r[0] = s, r[1] = n ? n : 1;
  }
  // compressing: the motion (j_motion()) of old's pixels scaled and shifted
  // to cur's mean and spread (every 2nd pixel of every 2nd row: a crop's
  // motion changes them little, an exposure change much)
  static void tn_motion(const i16* cur, const i16* old, int W, int H, int& dx, int& dy) {
    i64 sc = 0, sk = 0, qc = 0, qk = 0, n = 0;
    for (int y = 0; y < H; y += 2)
      for (int x = 0; x < W; x += 2) {
        const i64 u = cur[(sz)y * W + x], v = old[(sz)y * W + x];
        sc += u, sk += v, qc += u * u, qk += v * v, n++;
      }
    if (!n) return;
    const i64 mc = sc / n, mk = sk / n;
    auto isqrt = [](i64 v) -> i64 {
      i64 x = 0;
      for (i64 b = (i64)1 << 31; b; b >>= 1)
        if ((x + b) * (x + b) <= v) x += b;
      return x;
    };
    const i64 dc = isqrt(q_max<i64>(0, qc / n - mc * mc)), dk = isqrt(q_max<i64>(0, qk / n - mk * mk));
    const i64 g = dk ? q_clamp<i64>(dc * 256 / dk, 32, 2048) : 256;
    i16* t = (i16*)mem_alloc((sz)W * H * sizeof(i16));
    for (sz i = 0; i < (sz)W * H; i++) t[i] = (i16)q_clamp<i64>(((old[i] - mk) * g >> 8) + mc, -32768, 32767);
    j_motion(cur, t, W, H, dx, dy);
    mem_free(t);
  }
  bool fits_on;  // the fits made (fits_init(), at the first image: an
                 // archive of bytes alone needs none of their 800 KB)
  // (version 83) the steps each component's exact values' histograms were
  // started with; the histograms (jh_add()), 4 components by 64 places
  // (made at the first plane that takes them); this part's planes' flags
  // (whether each one's values take them: code_planes()) and the coded
  // plane's
  i32 vhq_[4][64];
  u32* vh_;
  bool vhf_[4], vhon_;
  // (the compressor's) the steps of each component's last part, and which
  // of them are known
  i32 vlq_[4][64];
  u8 vlr_;
  // (version 85) this part's planes' flags: whether each one's values take
  // komla-jpeg -3's contexts (ah, eh and dh) from its first row, with no
  // trial (code_planes(), vo_share())
  bool vof_[4];
  // (version 86) the match model: this part's planes' flags, whether each
  // one's blocks take it (code_planes(), vo_share()); for the coded plane,
  // where its flag is on, its tables (mt_open()): of each block's
  // neighbours' (mt_post()) and of each prefix of the symbols coded of a
  // block (its counts and values, in order: mt_sym()), each block's hash
  // (0: not yet coded), and whether it was its candidate's; the block's
  // candidate (null: none), how it was found (mtk_: 0 by the blocks to the
  // left and above, 1 by the one to the left, 2 above, 3 by a prefix),
  // the run of its symbols that were the candidate's (mtrun_) and how many
  // were not (mtmiss_), the run of blocks of the row that were their
  // candidate's (mtstk_), its prefix's hash so far and those it had, and
  // the count flags' counters (mt_bit()); and (version 87) the block
  // flag's: whether the block is its candidate's whole (mtcp_: coded so,
  // the rest of it not coded), the context of one not coded where the
  // block's whether it is is to be learnt (-1: none) and its candidate
  // then (mt_bflag()); (version 88) mtk_ 4: by an offset (mt_ibc(); from
  // version 89 also in place of one the keys found); (version 140) mtsh_,
  // each plane's whether it is shallow: its prefixes looked for and put up
  // to kMtDeep symbols alone (code_planes())
  bool vmf_[4], mtsh_[4];
  JMtTab mtn_, mtp_;
  u32* mth_;
  // (version 142) the prefix counters of a plane that takes the match
  // model and is not shallow (px_open()): a table of 64-byte lines
  // (pxm_ + 1 of them), each value's (px_line()) by its block's symbols so
  // far (mtph_), its plane and its family; null where the plane takes none
  u16* pxt_;
  u32 pxm_;
  bool px_v142_, px_v143_, px_v144_, px_v145_, px_v146_, px_v147_, px_v148_, px_v149_;  // (version 143: a luma's table up to 2^19 lines; 144: edges' counts take them; 145: a slot's owner decays; 146: few counts' input; 147: counts by the candidate's; 148: values' mixer rows by the candidate's state; 149: in a photograph's large plane too)
  u8* mthit_;
  const short* mtc_;
  int mtk_, mtrun_, mtmiss_, mtstk_, mtnp_;
  u32 mtph_, mtpk_[128];
  // (a symbol's prefix looked for where its candidate is next read: its
  // key, its plane (-1: none) and mtnp_ then: mt_sym(), mt_fin())
  u32 mtq_;
  int mtqc_, mtqn_;
  u16 mtf_[80][2];
  bool mtcp_;
  int mtbk_;
  const short* mtb0_;
  u16 mtbf_[40][2];
  // (version 88) offsets: this part's planes' flags (code_planes(): mtif_
  // 0 none, 1, or the plane's text lines' pitch in 1/16 pixel; mtix_ its
  // characters', 0 none) and, for the coded plane where its flag is on,
  // its pixels decoded so far (mt_post()), whether each block took an
  // offset and its offset, the plane, its pitches, the last four rows'
  // offsets (mtdy_), (the compressor's) the last eight offsets taken
  // (mtmo_, mtmn_ of them), the windows nearest a block (mt_isearch():
  // mtkx_, mtky_, mtkd_, mtkn_ of them), the means of the windows of the
  // pixels decoded so far (mtwm_, mt_iwm()) and those pixels' greatest
  // magnitude (mtpm_); whether the block's candidate is
  // an offset's window (mtis_), that window's coefficients, and the
  // offsets' counters (mt_ibc(): from version 89, 212 to 259 whether a
  // block whose keys found a candidate takes an offset; version 91, 260
  // to 519 whether a block takes one where the luma's took one, 520 to
  // 523 whether it is the luma's)
  i16* mtpx_;
  u8* mtiu_;
  i16* mtio_;
  int mtif_[4], mtix_[4], mtpl_, mtP16_, mtX16_, mtdy_[4], mtmo_[16], mtmn_, mtkx_[16], mtky_[16], mtkn_;
  i64 mtkd_[16];
  u64* mtev_;
  sz mtevn_;
  i16* mtwm_;
  int mtpm_;
  bool mtis_;
  const short* mtkv_;
  short mtib_[64];
  // (version 103) of a plane that takes the kept part's blocks where they
  // are, whether its blocks take the flag whether each is the kept block
  // (kbf_, kCtlKb), the flags of the row above and this row so far (kbr_)
  // and the flag's counters (kb_flag())
  bool kbf_[4];
  u8* kbr_;
  // (version 135) each plane's flag whether its edges are coded place by
  // place (kCtlEp, code_planes()), and the plane's being coded
  // (code_plane(): code_block()'s); ep_v135_ decompressing an archive of
  // version 135 or later
  bool epf_[4], ep_cur_, ep_v135_;
  u16 kbb_[24][2];
  u16 mti_[524][2];
  // (version 91) a part whose luma and a chroma plane of its size take
  // offsets (code_planes()): the luma's whether each block took one and
  // its offset (mtlu_, mtlo_: this state's, the luma plane's mtiu_ and
  // mtio_, kept until the chroma planes are coded); those a chroma plane
  // reads (mtru_, mtro_: this state's or, split, the luma state's); (the
  // compressor's, for the luma) the first such chroma plane (mtcc_) and
  // its pixels (mtcx_), whose windows the luma's offsets favour
  u8* mtlu_;
  i16* mtlo_;
  const u8* mtru_;
  const i16* mtro_;
  i16* mtcx_;
  int mtcc_;
  void mt_lfree() { free(mtlu_), free(mtlo_), mtlu_ = nullptr, mtlo_ = nullptr, mtru_ = nullptr, mtro_ = nullptr; }
  u32* vh(int c, int n) { return vh_ + ((sz)(c & 3) * 64 + (sz)n) * JH_N; }
  // (version 84, the DC's: a histogram of its values, jd_bin(), after
  // each component's 64)
  u32* vd(int c) { return vh_ + (sz)4 * 64 * JH_N + (sz)(c & 3) * JD_N; }
  u64 fits_prev;  // the blocks of the part before (planes_open(), version 60)
  // lossless images (code_ll()): the fits and the predictions' errors by
  // class, the samples coded (the mixers' rate), the tables' rows
  jols2 lfit[LL_NK];  // the fast and the slow fit (LL_FD, LL_FD2B)
  // (version 39) the fits of the predictions, without and with the frame
  // before (each of as many inputs as its class's predictions)
  jols2 lsfit[2][LL_NK];
  i32 ll_nl[LL_NK][16];  // the blend's error by class and level (as ll_err's)
  // (version 46) a mosaic's centre's move toward the fast fit, by kept frame
  // (0, 1) and class: the sums of the blend's error times the fit's distance
  // from the blend and of that distance squared, forgetting 2^-9
  i64 ll_cw[2][LL_NK][2];
  // (version 36) by context, without and with the frame before
  // (code_ll_group()): the blend's errors' sum and count, the sums of its
  // errors' magnitudes without the correction and with it (one record, one
  // cache line)
  struct alignas(16) LlBc {
    i32 s, ea, eb;
    u32 n;
  };
  LlBc ll_bc[2][LL_NK][2048];
  // (version 39) by context as ll_bc and activity's class: the sums of the
  // blend's errors' magnitudes with the fits' predictions and without
  u32 ll_sg[2][LL_NK][16][2];
  i32 ll_err[LL_NK][LL_NP + LL_ND + LL_NPX];
  u64 nsamp;
  int lcapb;
  bool ll_on;
  // (version 105) the offset code_ll() adds to the coded samples, and the
  // bits the compressor finds most of them use with it (ll_off())
  u32 llo_off;
  int llo_bits;
  // (version 18) a near-lossless JPEG-LS image's runs: whether one ends,
  // P(it does) by kLsT contexts at two rates, mixed (ls_bit(): weights by
  // the run's length so far)
  static const int kLsT = 4, kLsTn = 288;
  u16 lsr_c[kLsT][kLsTn][2];
  i32 lsr_w[8][2 * kLsT + 1];
  // version 11: the lossless image kept (its planes as coded, lk_w x lk_h
  // samples each); the fits, errors of an image that takes it as context
  // (ltm_init(), at the first)
  short* lk[4];
  int lk_nc, lk_w[4], lk_h[4];
  short* lk2[4];  // (LL_T2) the one kept before it
  int lk2_nc, lk2_w[4], lk2_h[4];
  jols2 tlfit[LL_NK];
  i32 tll_nl[LL_NK][16];
  i32 tll_err[LL_NK][LL_NP + LL_NPT + LL_ND + LL_NPX];
  bool ltm_on;
  // version 82: lossless parts that continue earlier ones (a TIFF's
  // strips and tiles, a DNG's). Each part coded as one mosaic of all its
  // components, of whole rows (code_ll_group()), is kept (LlEdge): its
  // last two rows, and while it is the latest, its rows' last kLlPad
  // samples; a later part of its form may take the rows above its first
  // from a kept part (ctl(kCtlLlA): the distance, 0 none) and the samples
  // left of its rows from the latest (ctl(kCtlLlL): 1 or 0). The
  // compressor picks those whose samples best continue the part's
  // (ll_stitch_pick())
  static constexpr int kLlPad = 10;                // code_ll_group()'s PAD
  static constexpr int kLlNe = (LL_NP + LL_NPT + LL_ND + LL_NPX + 7) & ~7;  // its LL_NE
  static constexpr int kLeN = 1024;                // the parts kept, at most
  static constexpr sz kLeBytes = (sz)4 << 20;      // their bytes
  struct LlEdge {
    int n, per, M0, h0;
    bool lst;  // it took the samples left of its rows from the part before
    bool kon;  // it took the kept image as context (its predictions' order)
    u16* b;    // its last row (M0 samples), then the row before
    u16* be;   // their predictions' errors (M0 x kLlNe each)
    i16* br;   // its last row's residuals
    u16* rc;   // its rows' last kLlPad samples (h0 x kLlPad): the latest's
    u16* re;   // their errors (h0 x kLlPad x kLlNe)
    i16* rr;   // their residuals
    sz bytes;
  };
  static sz le_col_bytes(int h0) { return (sz)h0 * kLlPad * (2 * sizeof(u16) + kLlNe * sizeof(u16)); }
  static sz le_all_bytes(int M0, int h0) { return (sz)M0 * (2 * sizeof(u16) + 2 * kLlNe * sizeof(u16) + sizeof(i16)) + le_col_bytes(h0); }
  LlEdge* le;  // a ring: le_n of them, the latest before le_at
  int le_n, le_at;
  sz le_bytes;
  LlEdge& le_rec(int d) { return le[(le_at - d + kLeN) % kLeN]; }
  void le_free_col(LlEdge& e) {
    if (!e.rc) return;
    mem_free(e.rc), mem_free(e.re), mem_free(e.rr);
    const sz b = le_col_bytes(e.h0);
    e.bytes -= b, le_bytes -= b, e.rc = nullptr, e.re = nullptr, e.rr = nullptr;
  }
  void le_free(LlEdge& e) {
    le_free_col(e);
    if (e.b) mem_free(e.b), mem_free(e.be), mem_free(e.br);
    le_bytes -= e.bytes;
    e.b = nullptr, e.be = nullptr, e.br = nullptr, e.bytes = 0;
  }
  void le_quit() {
    if (!le) return;
    while (le_n) le_free(le_rec(le_n)), le_n--;
    mem_free(le);
    le = nullptr;
  }
  bool le_fits_a(int d, int n, int per, int M0) {
    const LlEdge& e = le_rec(d);
    return e.b && e.n == n && e.per == per && e.M0 == M0;
  }
  bool le_fits_l(int n, int per, int h0) {
    if (!le_n) return false;
    const LlEdge& e = le_rec(1);
    return e.rc && e.n == n && e.per == per && e.h0 == h0 && e.M0 % per == 0;
  }
  // the part just coded (n planes P of rows st, read as a mosaic of M0
  // samples a row, h0 rows), kept: with its last two rows' errors e1, e2
  // and its last row's residuals r1 (code_ll_group()'s rows, past their
  // pads), its rows' last samples' errors re and residuals rr
  void le_push(int n, int per, int M0, int h0, bool lst, bool kon, word* const* P, const sz* st, const u16* e1, const u16* e2, const i16* r1, const u16* re, const i16* rr) {
    const sz bytes = le_all_bytes(M0, h0);
    if (!le) {
      le = (LlEdge*)mem_alloc(kLeN * sizeof(LlEdge));
      memset(le, 0, kLeN * sizeof(LlEdge));
    }
    if (le_n) le_free_col(le_rec(1));
    if (bytes > kLeBytes) return;
    while (le_n && (le_n == kLeN || le_bytes + bytes > kLeBytes)) le_free(le_rec(le_n)), le_n--;
    LlEdge& e = le[le_at];
    e.n = n, e.per = per, e.M0 = M0, e.h0 = h0, e.lst = lst, e.kon = kon, e.bytes = bytes;
    e.b = (u16*)mem_alloc((sz)2 * M0 * sizeof(u16));
    e.be = (u16*)mem_alloc((sz)2 * M0 * kLlNe * sizeof(u16));
    e.br = (i16*)mem_alloc((sz)M0 * sizeof(i16));
    e.rc = (u16*)mem_alloc((sz)h0 * kLlPad * sizeof(u16));
    e.re = (u16*)mem_alloc((sz)h0 * kLlPad * kLlNe * sizeof(u16));
    e.rr = (i16*)mem_alloc((sz)h0 * kLlPad * sizeof(i16));
    memcpy(e.be, e1, (sz)M0 * kLlNe * sizeof(u16)), memcpy(e.be + (sz)M0 * kLlNe, e2, (sz)M0 * kLlNe * sizeof(u16));
    memcpy(e.br, r1, (sz)M0 * sizeof(i16));
    memcpy(e.re, re, (sz)h0 * kLlPad * kLlNe * sizeof(u16)), memcpy(e.rr, rr, (sz)h0 * kLlPad * sizeof(i16));
    for (int r = 0; r < 2; r++)
      for (int X = 0; X < M0; X++) e.b[(sz)r * M0 + X] = P[X % n][(sz)(h0 - 1 - r) * st[X % n] + X / n];
    for (int y = 0; y < h0; y++)
      for (int j = 0; j < kLlPad; j++) {
        const int X = M0 - kLlPad + j;
        e.rc[(sz)y * kLlPad + j] = P[X % n][(sz)y * st[X % n] + X / n];
      }
    le_bytes += bytes;
    le_at = (le_at + 1) % kLeN, le_n++;
  }
  // compressing: the kept part whose last two rows best continue the
  // part's first two (the sum of the differences of the samples two rows
  // apart, as a camera's mosaic repeats), taken if nearer than the rows of
  // mid (md) the part has above it otherwise: rows of other tiles are still
  // nearer (two DNGs' tiles 0.034 % smaller than taking the nearest only
  // where its sum is at most 3/2 of that of the part's own rows 0..3 two
  // apart, the guard of md 0.003 % smaller than none); and whether the
  // latest's last samples continue the part's first of each row (a period
  // apart), taken where their differences' sum is at most four times that
  // of its own samples a period on (3/2 times 0.004 % larger, any 0.013 %)
  void ll_stitch_pick(word* const* P, const sz* st, int n, int per, int M0, int h0, i64 md, bool any_a, bool any_l, int& da, int& dl) {
    auto S = [&](int y, int X) -> i64 { return P[X % n][(sz)y * st[X % n] + X / n]; };
    const int r2 = h0 < 2 ? h0 : 2;
    if (any_a) {
      i64 mm = 0, best = -1;
      for (int r = 0; r < r2; r++)
        for (int X = 0; X < M0; X++) mm += q_abs64(S(r, X) - md);
      for (int d = 1; d <= le_n; d++) {
        if (!le_fits_a(d, n, per, M0)) continue;
        const u16* b = le_rec(d).b;
        i64 s = 0;
        for (int r = 0; r < r2; r++)
          for (int X = 0; X < M0 && (best < 0 || s < best); X++) s += q_abs64(S(r, X) - b[(sz)(1 - r) * M0 + X]);
        if (best < 0 || s < best) best = s, da = d;
      }
      if (best >= mm) da = 0;
    }
    if (any_l && M0 >= 2 * per) {
      const u16* r = le_rec(1).rc;
      i64 self = 0, s = 0;
      for (int y = 0; y < h0; y++)
        for (int j = 0; j < per; j++) self += q_abs64(S(y, j) - S(y, j + per)), s += q_abs64(S(y, j) - r[(sz)y * kLlPad + kLlPad - per + j]);
      dl = s <= 4 * self;
    }
  }
  // --- the part's
  JPlane pl[4];
  int npl;
  u64 img_total_;  // its blocks (planes_open())
  u64 img_luma_;   // (version 77) its luma's blocks
  u64 img_cb_;     // (version 125) its first chroma's
  bool split_;     // and whether it is split (split_planes())
  // version 77: the chroma planes' state, a JModel of its own (cw_new():
  // its families, fits, errors and trials), made at the first part with
  // more than one plane; cw_is_ in it
  JModel* cw_;
  bool cw_is_;
  // (version 77) a split part's: the luma's coder (lrc_, mapped at the
  // first), the luma rows coded (gate_: this state's gs_, which the chroma
  // state's thread waits on, and that state's the same), the thread; in
  // the chroma state, what it codes and the error it ended with, if any
  tc_rc<f_DEC>* lrc_;
  Gate* gate_;
  Gate gs_;
  Thread thr_;
  bool thr_on_;
  int cw_prec_, cw_keep_, cw_err_;
  char cw_why_[256];
  // (version 125) a split part's planes after its first chroma (Cr's): coded
  // by cr_, a third state (cr_new(): made at the first such part), in a
  // thread of its own, each row after the luma rows and the first chroma's
  // rows it reads. In the chroma state, that state (crs_: null where the
  // chroma state codes them), the first chroma's rows coded (crg_, which
  // the third state waits on: its cbg_), the thread (crt_, crt_on_)
  JModel* cr_;
  JModel* crs_;
  Gate crg_;
  Gate* cbg_;
  Thread crt_;
  bool crt_on_;
  // (version 101) -b (bands_: the run's level flag, kLevelBands): a part
  // of kBandMin blocks or more coded in two bands (band_planes()), the
  // second by bw_, a state of its own (made at the first such part; bw_is_
  // in it), in a thread (bthr_). bhalt_ set stops it (halt_ in it and in
  // its chroma state, read at each row); in it, what it codes and the error
  // it ended with, if any
  // (version 136) a split part's luma alone in two bands
  // (split_planes()): its upper rows by this state, its lower by bw_ in its
  // thread, raising bw_'s gs_ as it goes; (version 137) a gray part's luma
  // too, and in up to four bands, the third and fourth by bx_[0] and [1]
  // (lb_state()). The chroma states wait on the luma's rows before lbr_[0]
  // through gate_ and on each band's rows (from lbr_[i]) through lbg_[i],
  // lbn_ of them (luma_wait()). lb_v136_, lb_v137_ decompressing an archive
  // of version 136 or later (else such a part's every plane in two bands,
  // band_planes()), of 137 or later (else one band below the first at
  // most, a colour part's); lb_v138_ of 138 or later (else with -b too a
  // part split from kSplitMin chroma blocks, banded from kBandMin blocks);
  // lb_v139_ of 139 or later (else a luma that takes the match model not
  // banded); mt_v140_ of 140 or later (else no plane's match flag 2,
  // shallow)
  Gate* lbg_[3];
  int lbr_[3], lbn_;
  JModel* bx_[2];
  bool lb_v136_, lb_v137_, lb_v138_, lb_v139_, mt_v140_;
  // (compressing, version 139) the thousandths of the luma's blocks of
  // kVoNz nonzero AC values or more that are one before them again
  // (vo_share()), for lb_pick()
  i64 vm0_;
  // (version 137) a band's state: the band after it in the same thread
  // (lb_run()), null none; in a chroma state, its Cr thread's place
  // (cw_run()): 0 one of the run's (thr.inc's thr_free) taken as it starts,
  // 1 none, the thread beside them (a part's luma in bands with a thread
  // of their own, its chroma's threads mostly waiting on the luma's rows)
  JModel* lb_next_;
  u8 cw_crt_;
  bool bands_;
  JModel* bw_;
  bool bw_is_;
  Thread bthr_;
  bool bthr_on_;
  int bhalt_;
  const int* halt_;
  int bw_prec_, bw_keep_, bw_err_;
  char bw_why_[256];
  // the run's progress (pjpg.cpp's progress line; null none), in this
  // state and the others it makes: each row of blocks (or samples) added;
  // decompressing a part coded by the run's state through the run's coder
  // (pg_own_), the archive read so far set instead
  PjProg* pg_;
  bool pg_own_;
  // compressing, a row's bytes in the archive too (its coder's since pgo_;
  // where a thread of its own codes the plane's decisions, those it has
  // coded by then) and its share of the image's bits, g
  sz pgo_;
  sz pg_out() const { return __atomic_load_n(&this->rco_->n_put, __ATOMIC_RELAXED); }
  void pg_row(u64 k, u64 g) {
    if (ENC) {
      const sz o = pg_out();
      pg_->add(k, (u64)(sz)(o - pgo_), g), pgo_ = o;
    } else if (pg_own_)
      pg_->move(this->n_in);
    else
      pg_->add(k);
  }
  // (compressing) a guess of the bits row by of plane P takes in its scans:
  // 8 a block, 2 floor(log2 abs(v)) + 3 a nonzero AC value (dif_pick()'s); of
  // the rows of kPgRow, all taken as the first
  static constexpr int kPgRow = 16;
  static u64 pg_guess(const JPlane& P, int by) {
    const short* s = P.coef + (sz)by * (sz)P.w * 64;
    u64 b = 8 * (u64)P.w;
    for (int i = 0; i < P.w; i++, s += 64)
      for (u64 m = j_nzbits(s) & ~(u64)1; m; m &= m - 1) b += 2 * (u64)(32 - __builtin_clz((u32)q_abs((i32)s[__builtin_ctzll(m)]))) + 1;
    return b;
  }
  // (compressing) a plane's decisions coded by a thread of their own as
  // code_block() hands them over (pp_start()): the ring they go by, the
  // thread, its buffer, the error it ended with, if any
  Ring pr_;
  Thread pt_;
  bool pp_on_;
  u8* pp_buf_;
  int pp_err_;
  char pp_why_[256];
  // (code_block()'s, handing over) the stage of the -v counts it would
  // have set, and the next value's extras (pp_value(): xf PX_*, the
  // match's state, the rest)
  u8 pp_st_, pq_xf_, pq_mb_;
  struct PpExt {
    u32* hf;  // the histogram the value takes (jv_fam's hf), and adds to once coded
    i32 hpc, mcv;  // a DC's prediction (jv_fam's hpc); the match's candidate value
    u32 hbin, pad_;  // what it adds (jh_add(), jh_addb())
  } pq_;
  // (version 151) an edge value's and a DC's eight predictions (value()'s
  // zx), where the plane's values take them (zon_, code_plane()): each its
  // own distribution, in the value mixers beside the blend's. Before, the
  // mixers saw the blend alone, whose weights are by the errors around
  // whatever the value turns out to be. (Nine large photographs, the 19
  // validation photographs and komla-jpeg's test images together 0.19 %
  // smaller with the closed forms, 2 to 4 % faster to decompress: less a
  // decision's tail masses, two table reads and a division a bound, than
  // eight forms more in one vector.)
  bool zon_;
  jzx zq_;
  // their scales, from their errors e (av: -1 a prediction, 0 none) scaled
  // as the blend's error was by the block's so far (to over from)
  INLINE void zx_set(const i32* e, const i32* av, i32 to, i32 from, int psn) {
    const i32 f = to == from ? 256 : (i32)(q_min<i64>((i64)to * 256, (i64)1 << 30) / (from > 0 ? from : 1));
    const i32 g = q_min<i32>(f, 4096) * psn;
#ifdef PJPG_AVX2
    const __m256i v = _mm256_min_epi32(_mm256_loadu_si256((const __m256i*)e), _mm256_set1_epi32(32767));
    const __m256i s = _mm256_max_epi32(_mm256_min_epi32(_mm256_srli_epi32(_mm256_mullo_epi32(v, _mm256_set1_epi32(g)), 14), _mm256_set1_epi32(4095)), _mm256_set1_epi32(2));
    alignas(32) i32 k[8];
    _mm256_store_si256((__m256i*)k, s);
    const __m256i t = _mm256_setr_epi32((i32)jlt.t[k[0]], (i32)jlt.t[k[1]], (i32)jlt.t[k[2]], (i32)jlt.t[k[3]], (i32)jlt.t[k[4]], (i32)jlt.t[k[5]], (i32)jlt.t[k[6]], (i32)jlt.t[k[7]]);
    _mm256_store_si256((__m256i*)zq_.t, _mm256_and_si256(t, _mm256_loadu_si256((const __m256i*)av)));
#else
    for (int j = 0; j < 8; j++) zq_.t[j] = av[j] ? jlt.t[q_clamp<i32>((i32)(((u32)q_min<i32>(e[j], 32767) * (u32)g) >> 14), 2, 4095)] : 0;
#endif
  }

  void Init() {
    M::Init();
    fits_on = false, fits_prev = 0, vh_ = nullptr, vhon_ = false, vlr_ = 0;
    memset(vmf_, 0, sizeof vmf_), memset(mtsh_, 0, sizeof mtsh_);
    mtn_.Init(), mtp_.Init(), mth_ = nullptr, mthit_ = nullptr, mtc_ = nullptr, pxt_ = nullptr, pxm_ = 0;
    mtk_ = mtrun_ = mtmiss_ = mtstk_ = mtnp_ = 0, mtph_ = 0, mtq_ = 0, mtqc_ = -1, mtqn_ = 0;
    mtcp_ = false, mtbk_ = -1, mtb0_ = nullptr;
    mtpx_ = nullptr, mtiu_ = nullptr, mtio_ = nullptr, mtis_ = false, mtkv_ = nullptr, mtev_ = nullptr, mtevn_ = 0;
    mtwm_ = nullptr, mtpm_ = 0;
    mtlu_ = nullptr, mtlo_ = nullptr, mtru_ = nullptr, mtro_ = nullptr, mtcx_ = nullptr, mtcc_ = 0;
    memset(mtif_, 0, sizeof mtif_), memset(mtix_, 0, sizeof mtix_);
    memset(kbf_, 0, sizeof kbf_), kbr_ = nullptr;
    memset(epf_, 0, sizeof epf_), ep_cur_ = false, ep_v135_ = true;
    memset(vhf_, 0, sizeof vhf_);
    for (int i = 0; i < 3 * 2 * 8; i++)
      for (int j = 0; j < 8; j++) edge_err[i][j] = 256;
    for (int i = 0; i < 2; i++)
      for (int j = 0; j < 6; j++) dc_err[i][j] = 256;
    for (int i = 0; i < 2; i++)
      for (int j = 0; j < 8; j++) dc_err8[i][j] = 256;
    memset(gcfl, 0, sizeof gcfl);
    nblocks = 0;
    capb = 0;
    vs_[0] = vs_[1] = vs_[2] = 0, vt_ = 0;
    vcp_ = nullptr, vcq_ = nullptr, vcn_ = vcr_ = vci_ = 0, vc117_ = true;
    dp_v120_ = true, cs_v121_ = true, dl_v122_ = true, cc_v123_ = true, dr_v124_ = true, dc_v141_ = true, px_v142_ = true, px_v143_ = true, px_v144_ = true, px_v145_ = true, px_v146_ = true, px_v147_ = true, px_v148_ = true, px_v149_ = true, cr_v125_ = true, mo_v128_ = true, np_v129_ = true, fs_v132_ = true, fs_v133_ = true;
    for (int k = 0; k < 3; k++) vcu_[k] = 0;
    for (int k = 0; k < 6; k++) vcl_[k].p = nullptr, vcl_[k].n = 0;
    memset(vdec_, -1, sizeof vdec_);
    memset(vsq_, 0, sizeof vsq_);
    tcon_ = false;
    tm_sq = true, tn_on = tn_pk = false, ji_prec = 8;
    npl = 0;
    nsamp = 0;
    lcapb = 0;
    ll_on = false;
    llo_off = 0, llo_bits = 0;
    for (int t = 0; t < kLsT; t++)
      for (int k = 0; k < kLsTn; k++) lsr_c[t][k][0] = lsr_c[t][k][1] = 32768;
    for (int k = 0; k < 8; k++)
      for (int j = 0; j <= 2 * kLsT; j++) lsr_w[k][j] = j < 2 * kLsT ? 8192 : 0;
    lk_nc = 0, lk2_nc = 0, ltm_on = false;
    le = nullptr, le_n = le_at = 0, le_bytes = 0;
    img_total_ = img_luma_ = img_cb_ = 0, split_ = false, cw_ = nullptr, cw_is_ = false;
    cr_ = crs_ = nullptr, cbg_ = nullptr, crt_on_ = false;
    lrc_ = nullptr, gate_ = nullptr, thr_on_ = false, cw_prec_ = 8, cw_keep_ = 0, cw_err_ = 0, cw_why_[0] = 0;
    bands_ = false, bw_ = nullptr, bw_is_ = false, bthr_on_ = false, bhalt_ = 0, halt_ = nullptr;
    lbg_[0] = lbg_[1] = lbg_[2] = nullptr, lbr_[0] = lbr_[1] = lbr_[2] = lbn_ = 0, bx_[0] = bx_[1] = nullptr, lb_v136_ = lb_v137_ = lb_v138_ = lb_v139_ = mt_v140_ = true, vm0_ = 0, lb_next_ = nullptr, cw_crt_ = 0;
    pg_ = nullptr, pg_own_ = false, pgo_ = 0;
    bw_prec_ = 8, bw_keep_ = 0, bw_err_ = 0, bw_why_[0] = 0;
    ek_init();
    pp_on_ = false, pp_buf_ = nullptr, pp_err_ = 0, pp_why_[0] = 0, pp_st_ = 0, pq_xf_ = 0, pq_mb_ = 0, pq_ = {};
    edg = nullptr, edg_n = edg_at = 0, edg_bytes = 0;
    tm_on = false, kp_nc = 0, kp_mode = 0, keep_s = 0, kp_tr = false, kph_on_ = false, kp_v102_ = true, ks_v112_ = true, kb_v103_ = true, ll_v105_ = true, ll_v106_ = true, ll_v107_ = true;
    for (int c = 0; c < 4; c++) mvpx[c] = nullptr, mvtag[c] = nullptr, mvrow[c] = nullptr, scl[c].Init();
    lm_v = nullptr, lm_on = lm_pk = false, lm_t = 16, lm_nx = lm_ny = 0;
    for (int k = 0; k < kLmN; k++) lmc[k][0] = lmc[k][1] = 32768;
    sc_on = false, ks_on = false, ks_hint_on = false;
  }
  void tm_init() {
    for (int i = 0; i < 2 * 49; i++) j_ls_feats(tlsf[i], i / 49, i % 49, true, dp_v120_, cs_v121_), tls[i].Init(tlsf[i].n, fits_dec(0));
    for (int i = 0; i < 2 * 2 * 8; i++) {
      j_edge_feats(telsf[i], i / 16, (i / 8) % 2, i % 8 ? i % 8 : 1, true, dp_v120_, cs_v121_);
      tels[i].Init(telsf[i].n, fits_dec(1));
    }
    for (int i = 0; i < 2; i++) tdls[i].Init(11);
    for (int i = 0; i < 2; i++)
      for (int j = 0; j < 7; j++) tdc_err[i][j] = 256;
    tm_on = true;
  }
  // a set's forgetting (A -= A >> it at each solve, ols.inc): s 0 the
  // interior's, 1 the edges'; version 43: 7 and 5 (before, 6 each)
  int fits_dec(int s) const { return s ? 5 : 7; }
  void fits_init() {
    for (int i = 0; i < 2 * 49; i++) j_ls_feats(lsf[i], i / 49, i % 49, false, dp_v120_, cs_v121_), ls[i].Init(lsf[i].n, fits_dec(0)), ls_err[i] = 256;
    cc_rho[0] = cc_rho[1] = cc_rho[2] = 1 << 16;
    for (int i = 0; i < 2 * 2 * 8; i++) {
      j_edge_feats(elsf[i], i / 16, (i / 8) % 2, i % 8 ? i % 8 : 1, false, dp_v120_, cs_v121_);
      els[i].Init(elsf[i].n, fits_dec(1));
    }
    // (version 95: chroma's 20; version 120: one more, the directional
    // prediction's DC)
    for (int i = 0; i < 2; i++) dls[i].Init((i ? 20 : 16) + dp_v120_ + (i && cs_v121_ ? 4 : 0));
    fits_on = true;
    if (this->primed_) fits_prime();
  }
  // the fits' trained start (prior.inc): each fit's inputs and weights, in
  // the order of ls, els, dls
  // (version 120: jp_fits120, with the directional prediction's inputs;
  // version 121: the same, a chroma ls or els fit's last input, of the
  // luma's coefficient by its scale, weight 0, and the chroma DC fit's last
  // four, weights 0)
  void fits_prime() {
    const i32* p = dp_v120_ ? jp_fits120 : jp_fits;
    const i32* const pe = dp_v120_ ? jp_fits120 + sizeof jp_fits120 / sizeof *jp_fits120 : jp_fits + sizeof jp_fits / sizeof *jp_fits;
    // (and in its sums, as if seen R times: R by set, PLAN.md section 16)
    auto put = [&](jols& f, i64 R, int cfs) {
      const int m = p[0], x = cs_v121_ ? cfs : 0;
      if (m + x != f.n || f.n > JF_MAX) err_raise("internal: the fits are not prior.inc's");
      i32 w[JF_MAX] = {};
      memcpy(w, p + 1, m * sizeof *w);
      f.prime(w, R), p += 1 + m;
    };
    for (int i = 0; i < 2 * 49; i++) put(ls[i], 1 << 11, i >= 49);
    for (int i = 0; i < 2 * 2 * 8; i++) put(els[i], 1 << 10, i >= 16);
    for (int i = 0; i < 2; i++) put(dls[i], 1 << 10, i ? 4 : 0);
    if (p != pe) err_raise("internal: the fits are not prior.inc's");
  }
  void Quit() {
#if defined(PJ_PRIOR_DUMP) && !defined(PJ_REF_FLOAT)
    // (the trainer's build: the fits' weights as they end, "f set fit n
    // weight...", for IDX/prior.py)
    if (const char* fn = f_DEC || !fits_on ? nullptr : getenv("PJ_PRIOR_DUMP"))
      if (FILE* f = pj_dopen(fn)) {
        const jols* sets[3] = {ls, els, dls};
        const int cnt[3] = {2 * 49, 2 * 2 * 8, 2};
        for (int s = 0; s < 3; s++)
          for (int i = 0; i < cnt[s]; i++) {
            fprintf(f, "f %d %d %d", s, i, sets[s][i].n);
            for (int k = 0; k < sets[s][i].n; k++) fprintf(f, " %d", sets[s][i].w[k]);
            fprintf(f, "\n");
          }
        fclose(f);
      }
#endif
    if (fits_on) {
      for (auto& f : ls) f.Quit();
      for (auto& f : els) f.Quit();
      for (auto& f : dls) f.Quit();
      fits_on = false;
    }
    free(vh_), vh_ = nullptr;
    mt_close(), mt_lfree();
    if (ll_on) {
      for (auto& f : lfit) f.Quit();
      for (auto& f : lsfit[0]) f.Quit();
      ll_on = false;
    }
    if (ltm_on) {
      for (auto& f : tlfit) f.Quit();
      for (auto& f : lsfit[1]) f.Quit();
      ltm_on = false;
    }
    for (int c = 0; c < lk_nc; c++) mem_free(lk[c]);
    for (int c = 0; c < lk2_nc; c++) mem_free(lk2[c]);
    lk_nc = 0, lk2_nc = 0;
    le_quit();
    edges_quit();
    if (tm_on) {
      for (auto& f : tls) f.Quit();
      for (auto& f : tels) f.Quit();
      for (auto& f : tdls) f.Quit();
      tm_on = false;
    }
    kp_unhold();
    for (int c = 0; c < kp_nc; c++) mem_free(kp[c]);
    kp_nc = 0, kp_mode = 0, kp_tr = false;
    tmp_close();
    cw_stop();
    if (cw_) {
      cw_->Quit();
      tc_unmap(cw_, sizeof(JModel));
      cw_ = nullptr;
    }
    if (cr_) {
      cr_->Quit();
      tc_unmap(cr_, sizeof(JModel));
      cr_ = nullptr;
    }
    if (bw_) {
      bw_->Quit();
      tc_unmap(bw_, sizeof(JModel));
      bw_ = nullptr;
    }
    for (int i = 0; i < 2; i++)
      if (bx_[i]) {
        bx_[i]->Quit();
        tc_unmap(bx_[i], sizeof(JModel));
        bx_[i] = nullptr;
      }
    if (lrc_) {
      mem_free(lrc_->mem_take());
      tc_unmap(lrc_, sizeof(tc_rc<f_DEC>));
      lrc_ = nullptr;
    }
    mem_free(vcp_), vcp_ = nullptr;
    M::Quit();
  }
  // version 77: the chroma planes' state (cw_), started as this one was
  // (its families, its dumps' files <family>.c.dump), coding through a
  // coder of its own, its base
  void cw_new() {
    cw_ = (JModel*)tc_map(sizeof(JModel), "the chroma planes' model");
#ifdef PJPG_DUMP
    tc_dump_sfx = ".c";
#endif
    cw_->Init();
#ifdef PJPG_DUMP
    tc_dump_sfx = "";
#endif
    cw_->cw_is_ = true;
    cw_->tc_verbose = this->tc_verbose;
    cw_->eb_v130_ = this->eb_v130_, cw_->ct_v134_ = this->ct_v134_, cw_->zx_v151_ = this->zx_v151_;  // (its start by them)
    cw_->pg_ = pg_;
    cw_->start(this->rated_);
    cw_->vc117_ = vc117_, cw_->vcq_ = vcl_[0].p, cw_->vcn_ = ENC ? 0 : vcl_[0].n, cw_->dp_v120_ = dp_v120_, cw_->cs_v121_ = cs_v121_, cw_->dl_v122_ = dl_v122_, cw_->cc_v123_ = cc_v123_, cw_->dr_v124_ = dr_v124_, cw_->dc_v141_ = dc_v141_, cw_->px_v142_ = px_v142_, cw_->px_v143_ = px_v143_, cw_->px_v144_ = px_v144_, cw_->px_v145_ = px_v145_, cw_->px_v146_ = px_v146_, cw_->px_v147_ = px_v147_, cw_->px_v148_ = px_v148_, cw_->px_v149_ = px_v149_, cw_->np_v129_ = np_v129_, cw_->fs_v132_ = fs_v132_, cw_->fs_v133_ = fs_v133_;
  }
  // (version 125) the third state, the Cr plane's (cr_), started as this one
  // was (its dumps' files <family>.r.dump)
  void cr_new() {
    cr_ = (JModel*)tc_map(sizeof(JModel), "the Cr plane's model");
#ifdef PJPG_DUMP
    tc_dump_sfx = ".r";
#endif
    cr_->Init();
#ifdef PJPG_DUMP
    tc_dump_sfx = "";
#endif
    cr_->cw_is_ = true;
    cr_->tc_verbose = this->tc_verbose;
    cr_->eb_v130_ = this->eb_v130_, cr_->ct_v134_ = this->ct_v134_, cr_->zx_v151_ = this->zx_v151_;  // (its start by them)
    cr_->pg_ = pg_;
    cr_->start(this->rated_);
    cr_->vc117_ = vc117_, cr_->vcq_ = vcl_[3].p, cr_->vcn_ = ENC ? 0 : vcl_[3].n, cr_->dp_v120_ = dp_v120_, cr_->cs_v121_ = cs_v121_, cr_->dl_v122_ = dl_v122_, cr_->cc_v123_ = cc_v123_, cr_->dr_v124_ = dr_v124_, cr_->dc_v141_ = dc_v141_, cr_->px_v142_ = px_v142_, cr_->px_v143_ = px_v143_, cr_->px_v144_ = px_v144_, cr_->px_v145_ = px_v145_, cr_->px_v146_ = px_v146_, cr_->px_v147_ = px_v147_, cr_->px_v148_ = px_v148_, cr_->px_v149_ = px_v149_, cr_->np_v129_ = np_v129_, cr_->fs_v132_ = fs_v132_, cr_->fs_v133_ = fs_v133_;
  }
  // the chroma state's thread, if one runs: stopped (the luma's error, or
  // the run's) and joined
  void cw_stop() {
    if (!thr_on_) return;
    gs_.halt();
    thr_.join();
    thr_on_ = false;
  }
  // (the chroma state) its planes of the part, its error kept; (version
  // 125) its first alone where the third state (crs_) codes the others, in a
  // thread of its own (or after it: the run's planes then that state's, its
  // error this one's unless this one has its own)
  static void* cw_run(void* a) {
    JModel* m = (JModel*)a;
    JModel* const r = m->crs_;
    ErrTrap t;
    if (!setjmp(t.jb)) {
      err_push(t);
      if (r) {
        r->gate_ = m->gate_, r->lbn_ = m->lbn_, r->cbg_ = nullptr;
        for (int i = 0; i < 3; i++) r->lbg_[i] = m->lbg_[i], r->lbr_[i] = m->lbr_[i];
        m->crg_.open();
        r->cbg_ = &m->crg_;
        m->crt_on_ = m->crt_.start(cr_run, r, (sz)8 << 20, !m->cw_crt_);
        if (!m->crt_on_) r->cbg_ = nullptr, m->crg_.close();
        m->code_plane(m->cw_prec_, 1, m->cw_keep_);
      } else
        for (int c = 1; c < m->npl; c++) m->code_plane(m->cw_prec_, c, m->cw_keep_);
      err_pop(t);
    } else {
      m->cw_err_ = 1;
      memcpy(m->cw_why_, t.why, sizeof m->cw_why_);
    }
    if (r) {
      if (m->crt_on_) {
        if (m->cw_err_) m->crg_.halt();
        m->crt_.join();
        m->crt_on_ = false;
        m->crg_.close();
      } else if (!m->cw_err_)
        cr_run(r);
      if (r->cw_err_ && !m->cw_err_) m->cw_err_ = 1, memcpy(m->cw_why_, r->cw_why_, sizeof m->cw_why_);
      for (int c = 2; c < m->npl; c++) m->pl[c] = r->pl[c];
      r->gate_ = r->cbg_ = nullptr, r->lbn_ = 0;
    }
    return nullptr;
  }
  // (version 125: the third state, in its thread or the chroma state's) its
  // planes of the part, its error kept
  static void* cr_run(void* a) {
    JModel* m = (JModel*)a;
    ErrTrap t;
    if (!setjmp(t.jb)) {
      err_push(t);
      for (int c = 2; c < m->npl; c++) m->code_plane(m->cw_prec_, c, m->cw_keep_);
      err_pop(t);
    } else {
      m->cw_err_ = 1;
      memcpy(m->cw_why_, t.why, sizeof m->cw_why_);
    }
    return nullptr;
  }
  // (the chroma planes' state) the part's planes and what it takes from the
  // kept part, as this state's part p has them (img_clear() lets them go
  // without freeing them: p's)
  void img_from(const JModel& p) {
    npl = p.npl;
    for (int c = 0; c < 4; c++) pl[c] = p.pl[c];
    tcon_ = p.tcon_, tm_sq = p.tm_sq;
    kp_nc = p.kp_nc, kp_mode = p.kp_mode, kp_s = p.kp_s, keep_s = p.keep_s, kp_tr = p.kp_tr;
    for (int c = 0; c < 4; c++) {
      kp[c] = p.kp[c], kp_w[c] = p.kp_w[c], kp_h[c] = p.kp_h[c], kp_sx[c] = p.kp_sx[c], kp_sy[c] = p.kp_sy[c];
      memcpy(kp_q[c], p.kp_q[c], sizeof kp_q[c]);
      kp_pw[c] = p.kp_pw[c], kp_ph[c] = p.kp_ph[c], kp_rw[c] = p.kp_rw[c], kp_rh[c] = p.kp_rh[c];
      cur_rw[c] = p.cur_rw[c], cur_rh[c] = p.cur_rh[c];
      cur_ux[c] = p.cur_ux[c], cur_uy[c] = p.cur_uy[c], cur_cw[c] = p.cur_cw[c], cur_ch[c] = p.cur_ch[c];
      kp_ux[c] = p.kp_ux[c], kp_uy[c] = p.kp_uy[c], kp_cw[c] = p.kp_cw[c], kp_ch[c] = p.kp_ch[c];
      scl[c] = p.scl[c];
      mvpx[c] = p.mvpx[c], mvn[c] = p.mvn[c], mvtag[c] = p.mvtag[c], mvrow[c] = p.mvrow[c];
      memcpy(tn_y[c], p.tn_y[c], sizeof tn_y[c]);
      memcpy(tn_o[c], p.tn_o[c], sizeof tn_o[c]);
    }
    sc_on = p.sc_on, ks_on = p.ks_on;
    memcpy(ks_r, p.ks_r, sizeof ks_r);
    mv_dx = p.mv_dx, mv_dy = p.mv_dy;
    tn_on = p.tn_on, tn_pk = p.tn_pk, ji_prec = p.ji_prec, tn_lo = p.tn_lo, tn_sh = p.tn_sh, tn_su = p.tn_su;
    lm_on = p.lm_on, lm_pk = p.lm_pk, lm_t = p.lm_t, lm_nx = p.lm_nx, lm_ny = p.lm_ny, lm_v = p.lm_v;
    // (the fits of a part that takes a kept part's blocks: this state's own,
    // made at its first such part)
    if (p.tm_on && !tm_on) tm_init();
    memcpy(vhf_, p.vhf_, sizeof vhf_);
    memcpy(vof_, p.vof_, sizeof vof_);
    memcpy(vmf_, p.vmf_, sizeof vmf_), memcpy(mtsh_, p.mtsh_, sizeof mtsh_);
    memcpy(epf_, p.epf_, sizeof epf_);
    memcpy(mtif_, p.mtif_, sizeof mtif_), memcpy(mtix_, p.mtix_, sizeof mtix_);
    mtru_ = p.mtlu_, mtro_ = p.mtlo_;
    vh_open();
  }
  // (version 83) how much the values of a plane show the lattice of an
  // earlier quantization (a JPEG decoded and saved again at a finer one:
  // each place's magnitudes falling on the multiples of the step before
  // over this one, the others empty): how much fewer bits an order-0 code
  // of each place's magnitudes (1 to 255) takes than one of the same counts
  // smoothed (each the mean of it and the two beside it), in 2^-16 bits a
  // nonzero value; and K, how many places' magnitudes 2 to 255 (kVhPlaceN
  // or more) take half a bit a value fewer so, or more: a lattice that
  // shows at a few places alone (quality 93 after an earlier saving, the
  // magnitude 1's smoothed count no measure of it, as the counts fall
  // fastest there)
  static const i64 kVhLattice = 32768, kVhMinN = 256, kVhPlaceN = 64;  // (half a bit)
#ifdef PJPG_AVX2
  // a block's nonzero AC coefficients, bit k coefficient k's
  static INLINE u64 vh_nz(const short* s) {
    const __m256i z = _mm256_setzero_si256();
    const __m256i a = _mm256_cmpeq_epi16(_mm256_loadu_si256((const __m256i*)s), z);
    const __m256i b = _mm256_cmpeq_epi16(_mm256_loadu_si256((const __m256i*)(s + 16)), z);
    const __m256i c = _mm256_cmpeq_epi16(_mm256_loadu_si256((const __m256i*)(s + 32)), z);
    const __m256i d = _mm256_cmpeq_epi16(_mm256_loadu_si256((const __m256i*)(s + 48)), z);
    const u64 lo = (u32)_mm256_movemask_epi8(_mm256_permute4x64_epi64(_mm256_packs_epi16(a, b), 0xD8));
    const u64 hi = (u32)_mm256_movemask_epi8(_mm256_permute4x64_epi64(_mm256_packs_epi16(c, d), 0xD8));
    return ~(lo | hi << 32) & ~(u64)1;
  }
#endif
  // (its blocks b0 to b1's values into h: 64 rows of 257, row k
  // coefficient k's counts of |v| to 255 and over)
  static void vh_hist(const JPlane& P, sz b0, sz b1, u32* h) {
    for (sz b = b0; b < b1; b++) {
      const short* s = P.coef + b * 64;
#ifdef PJPG_AVX2
      for (u64 m = vh_nz(s); m; m &= m - 1) {
        const int k = (int)__builtin_ctzll(m);
#else
      for (int k = 1; k < 64; k++)
        if (s[k]) {
#endif
          const u32 a = q_abs((i32)s[k]);
          h[k * 257 + (a < 255 ? a : 255)]++;
        }
    }
  }
  static i64 vh_eval(const u32* h, i64& N, int& K) {
    N = 0, K = 0;
    i64 S = 0;
    for (int k = 1; k < 64; k++) {
      const u32* c = h + k * 257;  // (c[256] 0)
      for (int v = 1; v < 256; v++)
        if (c[v]) {
          const u64 s6 = v == 1 ? 3 * ((u64)c[1] + c[2]) : 2 * ((u64)c[v - 1] + c[v] + c[v + 1]);
          S += (i64)c[v] * ((i64)pj_lg(6 * (u64)c[v]) - (i64)pj_lg(s6));
          N += c[v];
        }
      i64 sk = 0, nk = 0;
      for (int v = 2; v < 256; v++)
        if (c[v]) {
          sk += (i64)c[v] * ((i64)pj_lg(6 * (u64)c[v]) - (i64)pj_lg(2 * ((u64)c[v - 1] + c[v] + c[v + 1])));
          nk += c[v];
        }
      K += nk >= kVhPlaceN && sk * 2 >= nk * 65536;
    }
    return N ? S / N : 0;
  }
  static i64 vh_score(const JPlane& P, i64& N, int& K) {
    N = 0, K = 0;
    u32* h = (u32*)calloc((sz)64 * 257, sizeof(u32));
    if (!h) return mem_short_ = true, 0;
    vh_hist(P, 0, (sz)P.w * (sz)P.h, h);
    const i64 S = vh_eval(h, N, K);
    free(h);
    return S;
  }
  // (version 85) how many of a plane's blocks of kVoNz nonzero AC values or
  // more (N, the first kVoCap of them) are one before them again exactly, in
  // thousandths of N: glyphs, icons and lines drawn again (a screenshot's
  // text, a chart; a photograph's none). A block of fewer values is no
  // sign: those repeat by chance (of a smooth grey ramp's blocks of one
  // value or more, 27 %; of its blocks of eight or more, none)
  static const i64 kVoNz = 8, kVoMinN = 256, kVoShare = 250, kVmShare = 1, kVmDeep = 64;
  static const int kMtDeep = 16;
  static const sz kVoCap = (sz)1 << 20;
  static INLINE bool vo_dense(const short* s) {
#ifdef PJPG_AVX2
    return __builtin_popcountll(vh_nz(s)) >= kVoNz;
#else
    int n = 0;
    for (int k = 1; k < 64; k++) n += s[k] != 0;
    return n >= kVoNz;
#endif
  }
  static i64 vo_share(const JPlane& P, i64& N) {
    N = 0;
    const sz nb = (sz)P.w * (sz)P.h;
    sz n = 0;
    for (sz b = 0; b < nb && n < kVoCap; b++) n += vo_dense(P.coef + b * 64);
    if (n < (sz)kVoMinN) return 0;
    sz cap = 1024;
    while (cap < 2 * n) cap *= 2;
    u32* t = (u32*)calloc(cap, sizeof(u32));  // (hashes, 0 none: 8 MB at most)
    if (!t) return mem_short_ = true, 0;
    // (r, the blocks less the hashes found, whatever their order: four
    // blocks' hashes at a time, their multiplications side by side)
    i64 r = 0;
    const short* q[4];
    int m = 0;
    for (sz b = 0; b <= nb; b++) {
      const bool e = b == nb || (sz)N == n;
      if (!e) {
        const short* s = P.coef + b * 64;
        if (!vo_dense(s)) continue;
        N++, q[m++] = s;
        if (m < 4) continue;
      }
      u32 h[4] = {2166136261u, 2166136261u, 2166136261u, 2166136261u};
      for (int j = m; j < 4; j++) q[j] = q[0];
      if (m)
        for (int k = 0; k < 64; k++)
          for (int j = 0; j < 4; j++) h[j] = (h[j] ^ (u16)q[j][k]) * 16777619u;
      for (int j = 0; j < m; j++) {
        const u32 g = h[j] | 1;
        sz i = (sz)(g ^ g >> 16) & (cap - 1);
        while (t[i] && t[i] != g) i = (i + 1) & (cap - 1);
        if (t[i])
          r++;
        else
          t[i] = g;
      }
      m = 0;
      if (e) break;
    }
    free(t);
    return r * 1000 / N;
  }
  // (compressing) the planes' vh_score() and vo_share(), in threads where
  // any of thr_free's is left: a job each plane's vo_share(), and its
  // vh_score()'s counts by pieces of kVhPiece blocks at most (summed):
  // big_420's 24 ms on one thread 9 ms (the same scores)
  static constexpr sz kVhPiece = (sz)1 << 16;
  struct PlScores {
    struct Job {
      int c;  // its plane, -1 for vo_share()
      sz b0, b1;
      u32* h;  // (vh: counts)
    };
    const JPlane* pl;
    i64 s[8], n[8];
    int k[8];
    Job j[4 + 64];
    int nj;
    u8 ms[4 + 64];  // (memory ran short: mem_short_ is the thread's)
    static void run(void* a, size_t i) {
      PlScores& p = *(PlScores*)a;
      Job& e = p.j[i];
      if (e.c < 0) {
        const int c = (int)e.b0;
        p.s[2 * c + 1] = vo_share(p.pl[c], p.n[2 * c + 1]);
      } else if (e.h)
        vh_hist(p.pl[e.c], e.b0, e.b1, e.h);
      p.ms[i] = mem_short_;
    }
    void make(const JPlane* P, int np) {
      pl = P, nj = 0;
      if (np > 4) np = 4;
      int f[4];  // (each plane's first vh job)
      for (int c = 0; c < np; c++) {
        j[nj++] = {-1, (sz)c, 0, nullptr};
        const sz nb = (sz)P[c].w * P[c].h;
        sz m = (nb + kVhPiece - 1) / kVhPiece;
        if (m < 1) m = 1;
        if (m > 16) m = 16;
        f[c] = nj;
        for (sz t = 0; t < m; t++) {
          u32* h = (u32*)calloc((sz)64 * 257, sizeof(u32));
          if (!h) mem_short_ = true;
          j[nj++] = {c, nb * t / m, nb * (t + 1) / m, h};
        }
      }
      if (nj > 2 && __atomic_load_n(&thr_free, __ATOMIC_RELAXED) > 0)
        par_for((size_t)nj, run, this);
      else
        for (int i = 0; i < nj; i++) run(this, (size_t)i);
      for (int i = 0; i < nj; i++)
        if (ms[i]) mem_short_ = true;
      for (int c = 0; c < np; c++) {
        const int e = c + 1 < np ? f[c + 1] - 1 : nj;
        bool ok = true;
        for (int i = f[c]; i < e; i++) ok &= j[i].h != nullptr;
        u32* h = j[f[c]].h;
        if (ok)
          for (int i = f[c] + 1; i < e; i++)
            for (sz x = 0; x < (sz)64 * 257; x++) h[x] += j[i].h[x];
        s[2 * c] = ok ? vh_eval(h, n[2 * c], k[2 * c]) : (n[2 * c] = 0, k[2 * c] = 0, 0);
        for (int i = f[c]; i < e; i++) free(j[i].h);
      }
    }
  };
  // ---- (version 86) the match model
  // A plane whose blocks repeat (a screenshot's glyphs, a chart's, a
  // photograph's clipped highlights) codes each block against a candidate,
  // a block before it: the last one whose neighbours to the left and above
  // were this block's (their hashes'), else whose neighbour to the left
  // was, else above; and where a symbol of the block (its counts and
  // values, in the order coded) is not the candidate's, the last block
  // whose symbols to there were this one's, where there is one. Each value
  // takes the candidate's at its place as an input to its decisions (jv_fam's
  // x[JV_NM]); each count, where the candidate's is not 0 and the flag of
  // its context has been 4/5 or more the candidate's, a flag whether it is
  // (mt_bit()). And (version 87) a block whose candidate has eight nonzero
  // AC values or more, a flag first whether it is the candidate's whole,
  // where that flag of its context has been 1/32 or more 1 (mt_bflag()).
  static INLINE u32 mt_hash(const short* s) {
    u32 h = 2166136261u;
    for (int k = 0; k < 64; k++) h = (h ^ (u16)s[k]) * 16777619u;
    return h | 1;
  }
  static INLINE u32 mt_mix(u32 h) {
    h ^= h >> 16, h *= 0x85ebca6bu, h ^= h >> 13, h *= 0xc2b2ae35u, h ^= h >> 16;
    return h | 1;
  }
  void mt_close() {
    mtn_.Quit(), mtp_.Quit(), free(mth_), free(mthit_), free(pxt_), pxt_ = nullptr;
    // (and no block copied: a plane without the match model reads mtcp_
    // too, after a plane whose last block coded was its candidate's)
    mth_ = nullptr, mthit_ = nullptr, mtc_ = nullptr, mtqc_ = -1, mtcp_ = false, mtbk_ = -1;
    if (mtiu_ != mtlu_) free(mtiu_);
    if (mtio_ != mtlo_) free(mtio_);
    free(mtpx_), free(mtcx_), mtpx_ = nullptr, mtiu_ = nullptr, mtio_ = nullptr, mtcx_ = nullptr, mtis_ = false;
    free(mtev_), mtev_ = nullptr, mtevn_ = 0;
    free(mtwm_), mtwm_ = nullptr, mtpm_ = 0;
    free(kbr_), kbr_ = nullptr;
    this->v_ac.mon = this->v_ah.mon = this->v_ed.mon = this->v_eh.mon = this->v_dc.mon = this->v_dh.mon = false;
  }
  void mt_open(int c) {
    mt_close();
    if (c < 4 && kbf_[c]) kb_open(c);
    if (c >= 4 || !vmf_[c]) return;
    const JPlane& P = pl[c];
    const sz nb = (sz)P.w * (sz)P.h;
    // (version 148) the values' mixer rows by the candidate's state, but in
    // a photograph's plane (mtsh_); (version 149) in one of 2^15 blocks or
    // more too (the rows learn too little in a smaller one: Kodak's at
    // quality 50 0.13 % to 0.18 % larger, 1024x1024 at quality 95 to 99 up
    // to 0.12 %; photographs of 8 megapixels 0.007 % to 0.04 % smaller)
    this->v_ac.mvh = this->v_ah.mvh = this->v_ed.mvh = this->v_eh.mvh = this->v_dc.mvh = this->v_dh.mvh =
        px_v148_ && (!mtsh_[c] || (px_v149_ && nb >= ((sz)1 << 15)));
    mth_ = (u32*)calloc(nb ? nb : 1, sizeof(u32));
    mthit_ = (u8*)calloc(nb ? nb : 1, 1);
    if (!mth_ || !mthit_) err_raise("out of memory: the match model's tables");
    mtn_.open(2 * nb), mtp_.open(4 * nb);
    if (px_v142_ && !mtsh_[c]) px_open(nb, c == 0 && px_v143_ && nb >= ((sz)1 << 15) ? 19 : 18);
    mtstk_ = 0, mtb0_ = nullptr;
    for (int i = 0; i < 80; i++) mtf_[i][0] = mtf_[i][1] = 32768;
    for (int i = 0; i < 40; i++) mtbf_[i][0] = mtbf_[i][1] = 8192;
    if (!mtif_[c]) return;
    mtpx_ = (i16*)calloc(nb ? nb * 64 : 1, sizeof(i16));
    if (c == 0 && mtlu_)
      mtiu_ = mtlu_, mtio_ = mtlo_;
    else
      mtiu_ = (u8*)calloc(nb ? nb : 1, 1), mtio_ = (i16*)calloc(nb ? nb * 2 : 1, sizeof(i16));
    if (!mtpx_ || !mtiu_ || !mtio_) err_raise("out of memory: the match model's pixels");
    if (ENC && c == 0 && mtlu_) {
      if (!(mtcx_ = (i16*)calloc(nb ? nb * 64 : 1, sizeof(i16)))) err_raise("out of memory: the match model's pixels");
      mt_ipix(mtcc_, mtcx_);
    }
    if (ENC && !(mtwm_ = (i16*)calloc(nb ? nb * 64 : 1, sizeof(i16)))) err_raise("out of memory: the match model's pixels");
    mtpl_ = c, mtP16_ = mtif_[c] >= 128 ? mtif_[c] : 0, mtX16_ = mtix_[c], mtmn_ = 0;
    mtdy_[0] = 0, mtdy_[1] = -8, mtdy_[2] = -16, mtdy_[3] = -24;
    for (int i = 0; i < 524; i++) mti_[i][0] = mti_[i][1] = 32768;
  }
  // (version 142) Prefix counters: of a plane that takes the match model
  // and is not shallow (a plane drawn again), each AC and edge value's
  // decisions take an input (jv_fam's pxl, x[JV_NP]) of counters that the
  // block's symbols so far pick (the match model's prefix, mtph_: the
  // block's count, its values and edge counts, in order), with its plane
  // and family: of the values that followed the same symbols before, the
  // frequencies, where the match model has the one block found by the
  // prefix. A line of kPxLine bytes for each (px_line(), prefetched as the
  // symbol before it is coded, mt_sym()), 2^18 lines (16 MB), fewer for a
  // plane of under 2^14 blocks (16 a block, at least 2^10). mma.jpg 3.8 %
  // smaller (its luma's lines 2.9 %, its chroma's 0.8 %; the AC values'
  // counters 3.0 %, the edge values' 1.0 %, the DC's none); 2^19 lines
  // 4.0 %, 2^17 3.5 %, 2^14 2.3 %; web pages saved at quality 75 and 90
  // 0.38 % and 0.27 % smaller (2^14 lines: 0.06 % and 0.04 % larger),
  // screenshots 0.12 % and 0.15 %, charts 0.3 % and 0.2 %, text in a
  // terminal and code 0.01 % larger. A counter's input by its count (a
  // quarter after one value, all from four) took 0.17 % more of those. A
  // value's line by its symbols but the last (prefetched a symbol sooner,
  // four slots of 8 cells) took 3.5 % off mma.jpg and decompressed slower
  // (its lines' continuations apart in the cache); counters each by its
  // decisions so far (a line each, not prefetched: 4.3 %) 45 % slower.
  // Photographs' planes that take the match model are shallow (version
  // 140) and take none: 9 of 28 game screenshots would be 0.01 % to 0.06 %
  // smaller, for the misses of a table of megabytes.
  // (version 143) A luma of 2^15 blocks or more takes 2^19 lines (32 MB):
  // mma.jpg (324K blocks) 0.21 % smaller, as fast (with 2 MB pages and
  // without), 16 MB more; a 3840x2160 crop of it 0.11 %, 0.6 % to 1.8 %
  // slower; a 2560x1600 crop 0.07 %, 1920x1080 (under 2^15 blocks) 0.03 %
  // for 0.6 %; a web page of 18K blocks 0.04 % for 1.5 % (a table's pages
  // made cost the same, whatever the image). mma.jpg's chroma at 2^19
  // lines too 0.008 % more, for 32 MB; its luma's at 2^20 0.34 %, 1.3 %
  // slower without 2 MB pages, 48 MB more
  static const sz kPxLine = 64;
  // (version 147) The 7x7 count of a block with a candidate (that does not
  // copy it, nor its flag decide the count) takes a row of counters, one a
  // decision node (px_row(), tc_fam's pxd: the input twice the stretched
  // P(0)), that the candidate's kind (mtk_) and count pick, 64 KB past the
  // prefix lines; and it and an edge's count with a candidate (mc its
  // count there) are coded by etree_h(), each decision by its state
  // against mc's (hs, as tc_fam::code()'s hint's), which picks the final
  // mixer's row and the hint's counters (x23). mma.jpg 0.088 % smaller,
  // its crops 0.08 % to 0.1 %, screenshots, code and text in a terminal
  // 1.4 % to 2.5 %, charts 1.2 % to 1.7 %, web pages 0.5 % to 0.8 %, as
  // fast; photographs the same bytes. Of mma.jpg: the 7x7 count's row
  // alone 0.037 % (its input 4 times the stretched P(0): 0.015 %, the
  // drawn set 0.014 % more; once: 0.040 %, 0.05 % less), its hint alone
  // 0.051 %, both 0.057 %; the row by a hash in the prefix lines (8 nodes
  // their own, the rest 7 slots) 0.016 %; by the plane too the same, by
  // the flag's strength or the candidate's neighbours more bytes; the
  // input at 3 times 0.079 % (the drawn set 0.01 % more); an edge's hint
  // only while the block's symbols are its candidate's 0.087 % (the drawn
  // set 0.09 % less).
  static const sz kPxRows = 250, kPxRowLines = kPxRows * 256 / kPxLine;  // (5 kinds, counts 0 to 49; 128 nodes)
  u16* pxr_;
  void px_open(sz nb, int lg) {
    sz n = (sz)1 << 10;
    while (n < 16 * nb && n < ((sz)1 << lg)) n *= 2;
    pxt_ = (u16*)calloc(n + kPxRowLines, kPxLine);
    if (!pxt_) err_raise("out of memory: the prefix counters");
    pxr_ = pxt_ + n * (kPxLine / sizeof(u16));
    pxm_ = (u32)(n - 1);
    this->v_ac.pxs = this->v_ed.pxs = this->v_ah.pxs = this->v_eh.pxs = px_v144_;
    this->v_ac.pxv = this->v_ed.pxv = this->v_ah.pxv = this->v_eh.pxv = px_v145_;
    this->v_ac.pxw = this->v_ed.pxw = this->v_ah.pxw = this->v_eh.pxw = px_v146_ ? 3 : 0;
    tc_made(pxt_, (n + kPxRowLines) * kPxLine, true);  // (a line is read before it is written)
  }
  // a value's hash, given its family pair k: its line (px_at()) its low
  // bits, its check (px_chk(), not 0) its top 16
  INLINE u32 px_hash(int k) const { return (u32)(((u64)(mtph_ ^ (u32)(mtpl_ * 2 + k + 1) * 0x9e3779b1u) * 0x9e3779b97f4a7c15ull) >> 32); }
  INLINE u16* px_at(u32 hv) const { return pxt_ + (sz)(hv & pxm_) * (kPxLine / sizeof(u16)); }
  static INLINE u16 px_chk(u32 hv) { return (u16)(hv >> 16 | 1); }
  // a value's line (k its family pair: 0 the AC values, 1 the edges' ...,
  // 2 the DC's none), given to the family that codes it (vs_[k]: the other
  // set, learning it while the plane's trial is on, takes none)
  // (version 144) an edge's count's (tc_fam's pxl, px_in()), in a slot of
  // the line of an edge value's (px_hash(1)): the symbol after a prefix is
  // an edge's count or a value, and the line is fetched already (mt_sym()).
  // mma.jpg 0.71 % smaller (a line of their own: the same), crops of it 0.4
  // % to 0.6 %, screenshots and web pages 0.01 % to 0.04 %; the 7x7 count
  // (the block's first symbol) by the keys of the blocks to the left and
  // above 49 bytes larger
  template <class F>
  INLINE void px_take(F& f, u32 hv) const {
    u16* l = px_at(hv);
    const u16 ck = px_chk(hv);
    u16* s = l[0] == ck ? l : l[16] == ck ? l + 16 : nullptr;
    if (!s) {
      s = (l[17] & 15) < (l[1] & 15) ? l + 16 : l;
      if (px_v145_ && (s[1] & 15) > 1) {  // (version 145: as jv_fam::pxslot())
        s[1] = (u16)(s[1] - 1);
        f.pxl = nullptr;
        return;
      }
      s[0] = ck, memset(s + 1, 0, 15 * sizeof(u16));
    }
    f.pxl = s, f.pxd = 0, f.pxr15 = px_v145_ ? kPxR145 : tc_pxr[15];
  }
  // (version 147) the 7x7 count's row r (the candidate's kind times 50
  // plus its count)
  template <class F>
  INLINE void px_row(F& f, u32 r) const {
    f.pxl = pxr_ + (sz)r * 128, f.pxd = 1, f.pxr15 = kPxR145;
  }
  template <class FA, class FH>
  INLINE void px_line(FA& a, FH& h, int k) const {
    a.pxl = h.pxl = nullptr;
    if (!pxt_ || k > 1) return;
    const u32 hv = px_hash(k);
    if (vs_[k])
      h.pxl = px_at(hv), h.pxc = px_chk(hv);
    else
      a.pxl = px_at(hv), a.pxc = px_chk(hv);
  }
  // the block's candidate, before it is coded
  void mt_pre(int c, int bx, int by) {
    mtc_ = nullptr, mtqc_ = -1, mtph_ = 0x3c6ef372u, mtnp_ = 0, mtis_ = false;
    if (!mth_) return;
    const JPlane& P = pl[c];
    const sz bi = (sz)by * (sz)P.w + (sz)bx;
    const u32 hl = bx ? mth_[bi - 1] : 0, ha = by ? mth_[bi - (sz)P.w] : 0;
    u32 f = 0;
    int k = 0;
    if (hl && ha) f = mtn_.find(mt_mix(hl * 0x9e3779b1u ^ ha)), k = 0;
    if (!f && hl) f = mtn_.find(mt_mix(hl ^ 0x51ed27u)), k = 1;
    if (!f && ha) f = mtn_.find(mt_mix(ha ^ 0x2c1b3c6du)), k = 2;
    if (f) mtc_ = P.coef + (sz)(f - 1) * 64, mtk_ = k, mtrun_ = mtmiss_ = 0;
  }
  // the block coded: its keys put (and its pixels, where the plane takes
  // offsets)
  void mt_post(int c, int bx, int by) {
    if (!mth_) return;
    mt_fin();
    const JPlane& P = pl[c];
    const sz bi = (sz)by * (sz)P.w + (sz)bx;
    const short* s = P.coef + bi * 64;
    if (mtpx_) j_block_pixels(s, P.q, mtpx_ + (sz)by * 8 * (sz)P.w * 8 + (sz)bx * 8, (sz)P.w * 8);
    if (ENC && mtwm_) {
      mt_iwm(mtpx_, P.w * 8, bx, by, mtwm_);
      const i16* o = mtpx_ + (sz)by * 8 * (sz)P.w * 8 + (sz)bx * 8;
      for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) mtpm_ = q_max<int>(mtpm_, q_abs((int)o[(sz)y * (sz)P.w * 8 + (sz)x]));
    }
    const bool hit = mtc_ && !memcmp(mtc_, s, 64 * sizeof *s);
    if (mtbk_ >= 0) mt_learn(mtbf_[mtbk_], !memcmp(mtb0_, s, 64 * sizeof *s)), mtbk_ = -1;
    mthit_[bi] = hit;
    mtstk_ = hit && bx ? mtstk_ + 1 : 0;
    mth_[bi] = mt_hash(s);
    const u32 hl = bx ? mth_[bi - 1] : 0, ha = by ? mth_[bi - (sz)P.w] : 0, b1 = (u32)(bi + 1);
    if (hl && ha) mtn_.put(mt_mix(hl * 0x9e3779b1u ^ ha), b1);
    if (hl) mtn_.put(mt_mix(hl ^ 0x51ed27u), b1);
    if (ha) mtn_.put(mt_mix(ha ^ 0x2c1b3c6du), b1);
    // (each prefix's key, but none past the eighth new one: the block's
    // longer prefixes are its own, which a later block takes only where it
    // goes on as this one did. All of them: of eight screenshots, 0.04 %
    // fewer bytes, mma.jpg 0.23 %, but a photograph's tables 90 MB more)
    // ((version 140) a shallow plane's up to kMtDeep)
    const int np = mtsh_[c] && mtnp_ > kMtDeep ? kMtDeep : mtnp_;
    const sz pm = mtp_.cap - 1;
    for (int i = 0; i < np && i < 4; i++) __builtin_prefetch(mtp_.t + ((sz)mtpk_[i] & pm));
    for (int i = 0, nn = 0; i < np && nn < 8; i++) {
      if (i + 4 < np) __builtin_prefetch(mtp_.t + ((sz)mtpk_[i + 4] & (mtp_.cap - 1)));
      nn += mtp_.put(mtpk_[i], b1);
    }
    // (the next block's neighbour keys' slots fetched for its mt_pre())
    if (bx + 1 < P.w) {
      const u32 nl = mth_[bi], na = by ? mth_[bi + 1 - (sz)P.w] : 0;
      const sz nm = mtn_.cap - 1;
      if (nl && na) __builtin_prefetch(mtn_.t + ((sz)mt_mix(nl * 0x9e3779b1u ^ na) & nm));
      if (nl) __builtin_prefetch(mtn_.t + ((sz)mt_mix(nl ^ 0x51ed27u) & nm));
      if (na) __builtin_prefetch(mtn_.t + ((sz)mt_mix(na ^ 0x2c1b3c6du) & nm));
    }
  }
  // a symbol of the block coded (sym: its place and value; miss, not the
  // candidate's or no candidate): its prefix's key; a miss takes the last
  // block of the same prefix as the candidate, where there is one (but not
  // in place of an offset's window: version 88)
  // (the find put off to where the candidate is next read, mt_fin(), and
  // its slot fetched now: the table is megabytes, and each symbol's context
  // made between)
  INLINE void mt_sym(int c, u32 sym, bool miss) {
    if (!mth_) return;
    mt_fin();
    mtph_ = mt_mix(mtph_ * 0x9e3779b1u ^ sym);
    if (mtnp_ < 128) mtpk_[mtnp_++] = mtph_;
    if (pxt_) __builtin_prefetch(px_at(px_hash(0))), __builtin_prefetch(px_at(px_hash(1)));
    if (miss && !mtis_ && !(mtsh_[c] && mtnp_ > kMtDeep)) {
      __builtin_prefetch(mtp_.t + ((sz)mtph_ & (mtp_.cap - 1)));
      mtq_ = mtph_, mtqc_ = c, mtqn_ = mtnp_;
    }
  }
  // the find mt_sym() put off (n: the place read next, its candidate's
  // value fetched where the candidate is new)
  INLINE void mt_fin(int n = 0) {
    if (mtqc_ < 0) return;
    const u32 f = mtp_.find(mtq_);
    const int c = mtqc_;
    mtqc_ = -1;
    if (f) {
      mtc_ = pl[c].coef + (sz)(f - 1) * 64, mtk_ = 3, mtrun_ = mtqn_, mtmiss_ = 0;
      __builtin_prefetch(mtc_ + n);
    }
  }
  // a value's or count's result against the candidate's
  INLINE void mt_res(i32 v, i32 cv) {
    if (!mtc_) return;
    if (v == cv)
      mtrun_++;
    else
      mtmiss_++, mtrun_ = 0;
  }
  // the match's state, jv_fam's mb: how the candidate was found, its misses
  // (0, 1, 2 or more) and its run (0 to 4 or more)
  INLINE int mt_state() const { return mtk_ * 15 + (mtmiss_ < 2 ? mtmiss_ : 2) * 5 + (mtrun_ < 4 ? mtrun_ : 4); }
  template <class FA, class FH>
  INLINE void mt_on(FA& a, FH& h, i32 cv) {
    const bool on = mtc_;
    a.mon = h.mon = on;
    if (on) {
      const int b = mt_state();
      a.mcv = h.mcv = cv, a.mb = h.mb = b;
    }
  }
  // the count flags: their contexts (the 7x7 count's by how the candidate
  // was found, the row's run of blocks that were their candidate's, and
  // whether the block above was; an edge count's, by how, the edge and the
  // block's run), whether one is coded (its counters' mean 4/5 or more),
  // the flag coded and learnt, or learnt alone (the count coded as it was)
  INLINE int mt_cctx(int bx, int by, int w) const {
    const int ha = by ? mthit_[(sz)(by - 1) * (sz)w + (sz)bx] : 0;
    return mtk_ * 8 + (mtstk_ < 3 ? mtstk_ : 3) * 2 + ha;
  }
  INLINE int mt_ectx(int edge) const { return 40 + mtk_ * 8 + edge * 4 + (mtrun_ < 3 ? mtrun_ : 3); }
  INLINE bool mt_strong(int k) const { return ((u32)mtf_[k][0] + mtf_[k][1]) >> 1 >= 52428; }
  static INLINE void mt_learn(u16* c, int b) {
    if (b)
      c[0] = (u16)(c[0] + ((65535 - c[0]) >> 4)), c[1] = (u16)(c[1] + ((65535 - c[1]) >> 7));
    else
      c[0] = (u16)(c[0] - (c[0] >> 4)), c[1] = (u16)(c[1] - (c[1] >> 7));
  }
  int mt_bit(u16* c, int b) {
    const u32 p1 = ((u32)c[0] + c[1]) >> 1;
    const u32 f = q_clamp<u32>((65536 - p1) >> 1, 64, 32704);
    uint bb = (uint)b;
    if (ENC && pp_on_) {  // (its coding the coding thread's, pp_bit())
      pp_bit(f, (int)bb);
      mt_learn(c, (int)bb);
      return (int)bb;
    }
    auto* r = this->rco_;
    if (!f_DEC && r->tc_verbose) {
      const u32 p12 = f >> 3;
      r->tc_bits[r->tc_stage] += pj_cost12[b ? 4096 - p12 : p12];
    }
    r->rc_Process(f, bb);
    mt_learn(c, (int)bb);
    return (int)bb;
  }
  // (version 88) offsets: a block of a plane that takes them (mtif_) whose
  // candidate is none, coded whole, takes as its candidate the window of the
  // plane's pixels decoded so far at an offset (x0, y0) the compressor
  // picks, the window's coefficients quantized as the block's (mt_iblock()):
  // text and other drawn content repeat at any place, not on the blocks'
  // grid. Whether the block takes one, coded by whether the blocks to the
  // left and above did; then whether its offset is the left block's, or the
  // block above's; else its rows' offset, one of the four last (most recent
  // first) or coded, and its columns'. Where the plane's text lines' pitch is
  // known (kCtlVi above 1, in 1/16 pixel), a rows' offset of k lines and r
  // rows (r -2 to 2) is coded as that, and where its characters' (kCtlVx) is,
  // a columns' offset too, with its sign; others as numbers of bits.
  // (the compressor's) how many windows mt_isearch() keeps (kIbcK), how
  // near a window is taken (kIbcT: its distance under kIbcT/16 of the
  // block's from none), the rows above a block searched at every column
  // where the characters' pitch is known (kIbcNF), and the distance from
  // none in its steps' units (its AC values times their steps) of the
  // blocks mt_itrial() counts again on their own (kIbcD)
  enum { kIbcK = 16, kIbcT = 5, kIbcNF = 8, kIbcB = 48, kIbcD = 256 };
  static INLINE bool mt_iok(int x0, int y0, int bx, int by, int W) {
    return x0 >= 0 && y0 >= 0 && x0 + 8 <= W && y0 <= by * 8 && (y0 + 8 <= by * 8 || x0 + 8 <= bx * 8);
  }
  // an offset's size ad as k pitches P16 (in 1/16 pixel, rounded) and r; true for k >= kmin and r -2 to 2
  static INLINE bool mt_ipm(int ad, int P16, int kmin, int& k, int& r) {
    k = (ad * 16 + P16 / 2) / P16, r = ad - ((k * P16 + 8) >> 4);
    return k >= kmin && r >= -2 && r <= 2;
  }
  // the window at (x0, y0) of plane pc's pixels px (mtpx_ if null), its coefficients quantized
  void mt_iblock(int x0, int y0, short* out, const i16* px = nullptr, int pc = -1) {
    const JPlane& P = pl[pc < 0 ? mtpl_ : pc];
    if (!px) px = mtpx_;
    const sz W = (sz)P.w * 8;
    i32 b[64];
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++) b[y * 8 + x] = px[(sz)(y0 + y) * W + (sz)(x0 + x)];
    i64 o[64];
    j_fdct(b, o);
    j_quantize(o, P, out);
  }
  // n bits of v, the first four by those before them, the rest by place (counters c0 to c0 + 31)
  int mt_ibits(int c0, int n, int v) {
    int r = 0;
    for (int i = n - 1; i >= 0; i--) {
      const int t = n - 1 - i;
      const int cx = c0 + (t < 4 ? ((1 << t) | (r & ((1 << t) - 1))) : 16 + q_min(t, 15));
      r = r << 1 | mt_bit(mti_[cx], ENC && ((v >> i) & 1));
    }
    return r;
  }
  // a pitch-coded size: k (kmax and below) and r
  int mt_ipc(int c0, int kmax, int P16, int k, int r) {
    k = mt_ibits(c0, 32 - __builtin_clz((u32)kmax), k);
    if (mt_bit(mti_[c0 + 32], r != 0)) {
      const int sg = mt_bit(mti_[c0 + 33], r < 0), m2 = mt_bit(mti_[c0 + 34], r == 2 || r == -2);
      r = (sg ? -1 : 1) * (1 + m2);
    } else
      r = 0;
    return ((k * P16 + 8) >> 4) + r;
  }
  // (the compressor's) the pixels of plane c whole
  void mt_ipix(int c, i16* px) {
    const JPlane& P = pl[c];
    for (int by = 0; by < P.h; by++) j_row_pixels(P.coef + (sz)by * (sz)P.w * 64, P.q, P.w, px + (sz)by * 8 * (sz)P.w * 8);
  }
  // (the compressor's) a block's distance from another (null: from none), its AC's
  static i64 mt_idist(const short* a, const short* b) {
    i64 d = 0;
    for (int k = 1; k < 64; k++) d += q_abs((i32)a[k] - (b ? b[k] : 0));
    return d;
  }
  // (the compressor's) a window's squared error from a block's pixels bp, its rows in the order ro, or
  // best or more where it is that far
  static u64 mt_issd(const i16* px, const i32* bp, int x0, int y0, int W, u64 best, const int* ro) {
    u64 s = 0;
    for (int i = 0; i < 8; i++) {
      const int y = ro[i];
      const i16* r = px + (sz)(y0 + y) * (sz)W + (sz)x0;
      const i32* b = bp + y * 8;
      i32 t = 0;
      for (int x = 0; x < 8; x++) {
        const i32 e = (i32)r[x] - b[x];
        t += e * e;
      }
      s += (u64)(u32)t;
      if (s >= best) return s;
    }
    return s;
  }
#ifdef PJPG_AVX2
  // (the compressor's) where no pixel's nor the block's magnitude is above 8191, the squared errors
  // of the windows at columns x[0] to x[7] of the row r from a row of the block's (b, in both
  // halves), in 16 bits, two windows a register (each below 2^31), added to a's (the row before's:
  // each sum below 2^32), in s; which are below best (bt: mt_ibt()), x[u] bit u
  static INLINE int mt_issd8(const i16* r, const __m256i b, const int* x, const __m256i bt, const __m256i a, u32* s) {
    __m256i m[4];
    for (int u = 0; u < 4; u++) {
      const __m256i w = _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)(r + x[u]))), _mm_loadu_si128((const __m128i*)(r + x[u + 4])), 1);
      const __m256i d = _mm256_sub_epi16(w, b);
      m[u] = _mm256_madd_epi16(d, d);
    }
    // (the low half's lanes the windows x[0] to x[3], the high half's x[4] to x[7])
    const __m256i h = _mm256_add_epi32(_mm256_hadd_epi32(_mm256_hadd_epi32(m[0], m[1]), _mm256_hadd_epi32(m[2], m[3])), a);
    _mm256_store_si256((__m256i*)s, h);
    return _mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(bt, _mm256_xor_si256(h, _mm256_set1_epi32((int)0x80000000)))));
  }
  // (mt_issd8()'s bt) best, its sign bit flipped, as 8 lanes; 2^31 - 1 where best is 2^32 or more
  // (two rows' errors below 2^32 - 1)
  static INLINE __m256i mt_ibt(u64 best) {
    return _mm256_set1_epi32(best >> 32 ? 0x7fffffff : (int)((u32)best ^ 0x80000000u));
  }
  // (the compressor's) mt_issd8()'s window at column x0 of row y0 after its first two rows (their
  // error s): the block's rows bq in the order ro, two at once, each two's error in 32 bits (below
  // 2^32), compared with best after each two (best or more where it is that far)
  static INLINE u64 mt_issd2r(const i16* px, const i16* bq, int x0, int y0, int W, u64 best, const int* ro, u64 s) {
    for (int i = 2; i < 8; i += 2) {
      const __m128i r0 = _mm_loadu_si128((const __m128i*)(px + (sz)(y0 + ro[i]) * (sz)W + (sz)x0));
      const __m128i r1 = _mm_loadu_si128((const __m128i*)(px + (sz)(y0 + ro[i + 1]) * (sz)W + (sz)x0));
      const __m256i d = _mm256_sub_epi16(_mm256_inserti128_si256(_mm256_castsi128_si256(r0), r1, 1), _mm256_loadu_si256((const __m256i*)(bq + i * 8)));
      const __m256i m = _mm256_madd_epi16(d, d);
      __m128i t = _mm_add_epi32(_mm256_castsi256_si128(m), _mm256_extracti128_si256(m, 1));
      t = _mm_add_epi32(t, _mm_shuffle_epi32(t, 0x4e));
      t = _mm_add_epi32(t, _mm_shuffle_epi32(t, 0xb1));
      s += (u32)_mm_cvtsi128_si32(t);
      if (s >= best) return s;
    }
    return s;
  }
#endif
  // (the compressor's) the means of the windows of pixels px (W wide) that block (bx, by) coded
  // makes whole (those whose last row and column are its), each floor((sum + 32) / 64), in wm (as
  // px): a window's squared error from a block is at least its sum's difference from the block's
  // squared over 64
  static void mt_iwm(const i16* px, int W, int bx, int by, i16* wm) {
    const int y0 = by * 8 >= 7 ? by * 8 - 7 : 0, x0 = bx * 8 >= 7 ? bx * 8 - 7 : 0, nc = bx * 8 + 8 - x0;
    i32 cs[15];
    for (int c = 0; c < nc; c++) {
      i32 t = 0;
      for (int i = 0; i < 8; i++) t += px[(sz)(y0 + i) * (sz)W + (sz)(x0 + c)];
      cs[c] = t;
    }
    for (int y = y0;; y++) {
      i32 t = 0;
      for (int c = 0; c < 8; c++) t += cs[c];
      i16* o = wm + (sz)y * (sz)W;
      for (int c = 0;; c++) {
        o[x0 + c] = (i16)((t + 32) >> 6);
        if (c + 8 >= nc) break;
        t += cs[c + 8] - cs[c];
      }
      if (y == by * 8) break;
      const i16 *a = px + (sz)y * (sz)W + (sz)x0, *b = a + (sz)8 * (sz)W;
      for (int c = 0; c < nc; c++) cs[c] += b[c] - a[c];
    }
  }
  static u64 mt_isqrt(u64 v) {
    u64 r = 0, b = (u64)1 << 62;
    while (b > v) b >>= 2;
    for (; b; b >>= 2)
      if (v >= r + b)
        v -= r + b, r = (r >> 1) + b;
      else
        r >>= 1;
    return r;
  }
#ifdef PJPG_AVX2
  // (mt_irow()'s) the errors of the row r of sixteen windows, from the row of the block's pixels b
  // (each as 16 lanes): lo, hi of windows 0 to 3 and 8 to 11, 4 to 7 and 12 to 15
  static INLINE void mt_irow16(const i16* r, const __m256i* b, __m256i& lo, __m256i& hi) {
    lo = hi = _mm256_setzero_si256();
    for (int j = 0; j < 8; j += 2) {
      const __m256i d0 = _mm256_sub_epi16(_mm256_loadu_si256((const __m256i*)(r + j)), b[j]);
      const __m256i d1 = _mm256_sub_epi16(_mm256_loadu_si256((const __m256i*)(r + j + 1)), b[j + 1]);
      const __m256i u0 = _mm256_unpacklo_epi16(d0, d1), u1 = _mm256_unpackhi_epi16(d0, d1);
      lo = _mm256_add_epi32(lo, _mm256_madd_epi16(u0, u0)), hi = _mm256_add_epi32(hi, _mm256_madd_epi16(u1, u1));
    }
  }
#endif
  // (the compressor's) the squared errors of the windows at columns x0 to x1 of row y0 (e[x] that of
  // column x): each exact, or a part of it that is best or more. Sixteen windows at once, a row of
  // them at a time, till none is below best (in vectors: a screenshot of text compressed in 14 % less
  // time, one of code 5 %); where the row's windows' means wm are given, sixteen whose means are all
  // outside mlo to mhi (theirs best or more) skipped; where sm (no pixel's nor the block's magnitude
  // above 8191), a row's errors in 16 bits, two pixels' at once (_mm256_madd_epi16), the block's
  // pixels bw (each as 16 lanes); where best is also below 2^31, the sums in 32 bits and up to 64
  // sixteens at a time, a row of all of them at a time, each sixteen taken on or not without a branch
  // (a screenshot of a web page compressed in 16 % less time, one of text 11 %). Of each sixteen,
  // gk whether any is below best (the e of those of which none is not written); the number of
  // sixteens, the windows after them each in e (best or more where its mean is outside)
  static int mt_irow(const i16* px, const i32* bp, const i16* bw, int x0, int x1, int y0, int W, u64 best, const int* ro, u64* e, const i16* wm, int mlo, int mhi, u8* gk, bool sm) {
    int x = x0;
#ifdef PJPG_AVX2
    const __m256i wlo = _mm256_set1_epi16((short)mlo), whi = _mm256_set1_epi16((short)mhi);
    const bool b32 = best < ((u64)1 << 31);
    const __m256i bv32 = _mm256_set1_epi32(b32 ? (int)best : 0);
    // (a row's errors in 32 bits, as mt_issd()'s, by _mm256_mullo_epi32;
    // their sums in 64, compared with best as signed numbers, the sign bit
    // flipped)
    const __m256i sg = _mm256_set1_epi64x((long long)0x8000000000000000ull), bs = _mm256_set1_epi64x((long long)(best ^ 0x8000000000000000ull));
    if (sm && b32) {
      // (a row's errors below 2^31, as best is: each window's sum kept at
      // most best (one at best is above it already), best and a row's below
      // 2^32; sl, sh windows 0 to 3 and 8 to 11, 4 to 7 and 12 to 15, as
      // _mm256_unpacklo_epi16() and _mm256_unpackhi_epi16() order them.
      // The sixteens with a window within the means, then of them those with
      // one below best after each row, in cg, c2; their sums in s0)
      const __m256i* bb = (const __m256i*)bw;
      const int G = (x1 - x0 + 1) >> 4;
      for (int g0 = 0; g0 < G; g0 += 64) {
        const int g1 = g0 + 64 < G ? g0 + 64 : G;
        int cg[64], n = 0;
        for (int g = g0; g < g1; g++) {
          int in = 1;
          if (wm) {
            const __m256i m = _mm256_loadu_si256((const __m256i*)(wm + x0 + 16 * g));
            in = _mm256_movemask_epi8(_mm256_or_si256(_mm256_cmpgt_epi16(wlo, m), _mm256_cmpgt_epi16(m, whi))) != -1;
          }
          gk[g] = 0, cg[n] = g, n += in;
        }
        alignas(32) __m256i s0[128];
        int c2[64], k = 0;
        const i16* r0 = px + (sz)(y0 + ro[0]) * (sz)W + (sz)x0;
        for (int t = 0; t < n; t++) {
          __m256i lo, hi;
          mt_irow16(r0 + (sz)(16 * cg[t]), bb, lo, hi);
          const __m256i sl = _mm256_min_epu32(lo, bv32), sh = _mm256_min_epu32(hi, bv32);
          const __m256i lt = _mm256_or_si256(_mm256_cmpgt_epi32(bv32, sl), _mm256_cmpgt_epi32(bv32, sh));
          s0[2 * t] = sl, s0[2 * t + 1] = sh;
          c2[k] = t, k += !_mm256_testz_si256(lt, lt);
        }
        for (int i = 1; i < 8 && k; i++) {
          const i16* ri = px + (sz)(y0 + ro[i]) * (sz)W + (sz)x0;
          int k2 = 0;
          for (int u = 0; u < k; u++) {
            const int t = c2[u];
            __m256i lo, hi;
            mt_irow16(ri + (sz)(16 * cg[t]), bb + i * 8, lo, hi);
            const __m256i sl = _mm256_min_epu32(_mm256_add_epi32(s0[2 * t], lo), bv32);
            const __m256i sh = _mm256_min_epu32(_mm256_add_epi32(s0[2 * t + 1], hi), bv32);
            const __m256i lt = _mm256_or_si256(_mm256_cmpgt_epi32(bv32, sl), _mm256_cmpgt_epi32(bv32, sh));
            s0[2 * t] = sl, s0[2 * t + 1] = sh;
            c2[k2] = t, k2 += !_mm256_testz_si256(lt, lt);
          }
          k = k2;
        }
        for (int u = 0; u < k; u++) {
          const int t = c2[u], xx = x0 + 16 * cg[t];
          const __m256i sl = s0[2 * t], sh = s0[2 * t + 1];
          gk[cg[t]] = 1;
          _mm256_storeu_si256((__m256i*)(e + xx), _mm256_cvtepu32_epi64(_mm256_castsi256_si128(sl)));
          _mm256_storeu_si256((__m256i*)(e + xx + 4), _mm256_cvtepu32_epi64(_mm256_castsi256_si128(sh)));
          _mm256_storeu_si256((__m256i*)(e + xx + 8), _mm256_cvtepu32_epi64(_mm256_extracti128_si256(sl, 1)));
          _mm256_storeu_si256((__m256i*)(e + xx + 12), _mm256_cvtepu32_epi64(_mm256_extracti128_si256(sh, 1)));
        }
      }
      x = x0 + 16 * G;
    }
    for (; x + 15 <= x1; x += 16) {
      if (wm) {
        const __m256i m = _mm256_loadu_si256((const __m256i*)(wm + x));
        if (_mm256_movemask_epi8(_mm256_or_si256(_mm256_cmpgt_epi16(wlo, m), _mm256_cmpgt_epi16(m, whi))) == -1) {
          gk[(x - x0) >> 4] = 0;
          continue;
        }
      }
      __m256i a0 = _mm256_setzero_si256(), a1 = a0, a2 = a0, a3 = a0, lt = a0;
      if (sm) {
        // (a0 to a3 windows 0 to 3, 8 to 11, 4 to 7, 12 to 15: as
        // _mm256_unpacklo_epi16() and _mm256_unpackhi_epi16() order them;
        // best 2^31 or more)
        for (int i = 0; i < 8; i++) {
          const i16* r = px + (sz)(y0 + ro[i]) * (sz)W + (sz)x;
          const i32* b = bp + ro[i] * 8;
          __m256i lo = _mm256_setzero_si256(), hi = lo;
          for (int j = 0; j < 8; j += 2) {
            const __m256i d0 = _mm256_sub_epi16(_mm256_loadu_si256((const __m256i*)(r + j)), _mm256_set1_epi16((short)b[j]));
            const __m256i d1 = _mm256_sub_epi16(_mm256_loadu_si256((const __m256i*)(r + j + 1)), _mm256_set1_epi16((short)b[j + 1]));
            const __m256i u0 = _mm256_unpacklo_epi16(d0, d1), u1 = _mm256_unpackhi_epi16(d0, d1);
            lo = _mm256_add_epi32(lo, _mm256_madd_epi16(u0, u0)), hi = _mm256_add_epi32(hi, _mm256_madd_epi16(u1, u1));
          }
          a0 = _mm256_add_epi64(a0, _mm256_cvtepu32_epi64(_mm256_castsi256_si128(lo)));
          a1 = _mm256_add_epi64(a1, _mm256_cvtepu32_epi64(_mm256_extracti128_si256(lo, 1)));
          a2 = _mm256_add_epi64(a2, _mm256_cvtepu32_epi64(_mm256_castsi256_si128(hi)));
          a3 = _mm256_add_epi64(a3, _mm256_cvtepu32_epi64(_mm256_extracti128_si256(hi, 1)));
          lt = _mm256_or_si256(_mm256_or_si256(_mm256_cmpgt_epi64(bs, _mm256_xor_si256(a0, sg)), _mm256_cmpgt_epi64(bs, _mm256_xor_si256(a1, sg))),
                               _mm256_or_si256(_mm256_cmpgt_epi64(bs, _mm256_xor_si256(a2, sg)), _mm256_cmpgt_epi64(bs, _mm256_xor_si256(a3, sg))));
          if (_mm256_testz_si256(lt, lt)) break;
        }
        if (!(gk[(x - x0) >> 4] = !_mm256_testz_si256(lt, lt))) continue;
        _mm256_storeu_si256((__m256i*)(e + x), a0), _mm256_storeu_si256((__m256i*)(e + x + 4), a2);
        _mm256_storeu_si256((__m256i*)(e + x + 8), a1), _mm256_storeu_si256((__m256i*)(e + x + 12), a3);
        continue;
      }
      for (int i = 0; i < 8; i++) {
        const i16* r = px + (sz)(y0 + ro[i]) * (sz)W + (sz)x;
        const i32* b = bp + ro[i] * 8;
        __m256i lo = _mm256_setzero_si256(), hi = lo;
        for (int j = 0; j < 8; j++) {
          const __m256i v = _mm256_loadu_si256((const __m256i*)(r + j)), bj = _mm256_set1_epi32(b[j]);
          const __m256i dl = _mm256_sub_epi32(_mm256_cvtepi16_epi32(_mm256_castsi256_si128(v)), bj);
          const __m256i dh = _mm256_sub_epi32(_mm256_cvtepi16_epi32(_mm256_extracti128_si256(v, 1)), bj);
          lo = _mm256_add_epi32(lo, _mm256_mullo_epi32(dl, dl)), hi = _mm256_add_epi32(hi, _mm256_mullo_epi32(dh, dh));
        }
        a0 = _mm256_add_epi64(a0, _mm256_cvtepu32_epi64(_mm256_castsi256_si128(lo)));
        a1 = _mm256_add_epi64(a1, _mm256_cvtepu32_epi64(_mm256_extracti128_si256(lo, 1)));
        a2 = _mm256_add_epi64(a2, _mm256_cvtepu32_epi64(_mm256_castsi256_si128(hi)));
        a3 = _mm256_add_epi64(a3, _mm256_cvtepu32_epi64(_mm256_extracti128_si256(hi, 1)));
        lt = _mm256_or_si256(_mm256_or_si256(_mm256_cmpgt_epi64(bs, _mm256_xor_si256(a0, sg)), _mm256_cmpgt_epi64(bs, _mm256_xor_si256(a1, sg))),
                             _mm256_or_si256(_mm256_cmpgt_epi64(bs, _mm256_xor_si256(a2, sg)), _mm256_cmpgt_epi64(bs, _mm256_xor_si256(a3, sg))));
        if (_mm256_testz_si256(lt, lt)) break;
      }
      if (!(gk[(x - x0) >> 4] = !_mm256_testz_si256(lt, lt))) continue;
      _mm256_storeu_si256((__m256i*)(e + x), a0), _mm256_storeu_si256((__m256i*)(e + x + 4), a1);
      _mm256_storeu_si256((__m256i*)(e + x + 8), a2), _mm256_storeu_si256((__m256i*)(e + x + 12), a3);
    }
#endif
    for (; x + 15 <= x1; x += 16) {
      if (wm) {
        int in = 0;
        for (int t = 0; t < 16; t++) in |= wm[x + t] >= mlo && wm[x + t] <= mhi;
        if (!in) {
          gk[(x - x0) >> 4] = 0;
          continue;
        }
      }
      u64 acc[16] = {};
      int any = 1;
      for (int i = 0; i < 8; i++) {
        const i16* r = px + (sz)(y0 + ro[i]) * (sz)W + (sz)x;
        const i32* b = bp + ro[i] * 8;
        i32 rs[16] = {};
        for (int j = 0; j < 8; j++)
          for (int t = 0; t < 16; t++) {
            const i32 d = (i32)r[t + j] - b[j];
            rs[t] += d * d;
          }
        any = 0;
        for (int t = 0; t < 16; t++) acc[t] += (u32)rs[t], any |= acc[t] < best;
        if (!any) break;
      }
      if ((gk[(x - x0) >> 4] = (u8)any)) memcpy(e + x, acc, sizeof acc);
    }
    const int ng = (x - x0) >> 4;
    for (; x <= x1; x++) e[x] = wm && (wm[x] < mlo || wm[x] > mhi) ? best : mt_issd(px, bp, x, y0, W, best, ro);
    return ng;
  }
  // (the compressor's) the windows nearest the block cur at (bx, by) of plane pc, pixels px: of those of
  // the seeds (ns of them), of the band of rows above it and, at a line pitch P16, of the rows within
  // one of its multiples (first the rows of the last four rows' offsets), there at a characters' pitch
  // X16 its columns', within XR of it: the K of least squared error (none more than 4 times the
  // least's), and their coefficients' distances (mtkx_, mtky_, mtkd_, mtkn_ of them); the least error
  // (0: one exact, the search stopped)
  u64 mt_isearch(const short* cur, int pc, const i16* px, int pm, int bx, int by, int band, int P16, int X16, int K, int XR, const int* seed, int ns) {
    const JPlane& P = pl[pc];
    const int W = P.w * 8;
    i32 bp[64];
    j_idct(cur, P.q, bp);
    const i32 d8 = (i32)cur[0] * P.q[0];
    i64 sb = 0;
    for (int k = 0; k < 64; k++) bp[k] = q_clamp<i32>(bp[k] + d8, -32768, 32767), sb += bp[k], pm = q_max<int>(pm, q_abs(bp[k]));
    const bool sm = pm <= 8191;
    // its rows by how much they vary, most first: a window not the block's
    // fails sooner (code75.jpg compressed in 35 % less time)
    int ro[8];
    i64 v[8];
    for (int y = 0; y < 8; y++) {
      i64 s = 0, s2 = 0;
      for (int x = 0; x < 8; x++) s += bp[y * 8 + x], s2 += (i64)bp[y * 8 + x] * bp[y * 8 + x];
      v[y] = s2 * 8 - s * s, ro[y] = y;
    }
    for (int i = 1; i < 8; i++)
      for (int j = i; j > 0 && v[ro[j]] > v[ro[j - 1]]; j--) {
        const int t = ro[j];
        ro[j] = ro[j - 1], ro[j - 1] = t;
      }
    i16 bq[64];
    for (int i = 0; i < 64; i++) bq[i] = (i16)bp[ro[i >> 3] * 8 + (i & 7)];
    alignas(32) i16 bw[64 * 16];
#ifdef PJPG_AVX2
    if (sm)
      for (int i = 0; i < 64; i++) _mm256_store_si256((__m256i*)(bw + 16 * i), _mm256_set1_epi16(bq[i]));
#endif
    u64 ks[kIbcK], best = ~(u64)0;
    int kx[kIbcK], ky[kIbcK], kn = 0;
    auto put = [&](u64 s, int xx, int yy) {
      for (int i = 0; i < kn; i++)
        if (kx[i] == xx && ky[i] == yy) return;
      int i = kn < K ? kn++ : K - 1;
      for (; i > 0 && ks[i - 1] > s; i--) ks[i] = ks[i - 1], kx[i] = kx[i - 1], ky[i] = ky[i - 1];
      ks[i] = s, kx[i] = xx, ky[i] = yy;
      if (kn == K) best = ks[K - 1];
      if (ks[0] * 4 < best) best = ks[0] * 4;
    };
    const int xlo = bx * 8 - XR > 0 ? bx * 8 - XR : 0;
    int xs[1028], nxs = 0;
    if (X16)
      for (int k = 0; nxs < 1018; k++) {
        const int d = (k * X16 + 8) >> 4;
        if (d - 1 > XR) break;
        for (int r = -1; r <= 1; r++) {
          if (bx * 8 + d + r >= xlo && bx * 8 + d + r <= W - 8 && d + r <= XR) xs[nxs++] = bx * 8 + d + r;
          if (k && bx * 8 - d + r >= xlo && bx * 8 - d + r <= W - 8 && d - r <= XR) xs[nxs++] = bx * 8 - d + r;
        }
      }
    if (mtevn_ < (sz)W) {
      free(mtev_), mtevn_ = 0;
      if (!(mtev_ = (u64*)malloc((size_t)(W + W / 128 + 2) * sizeof(u64)))) err_raise("out of memory: the offsets' search");
      mtevn_ = (sz)W;
    }
    u64* ev = mtev_;
    u8* gk = (u8*)(mtev_ + W);
    // the windows' means (the coded plane's) and, as best now is, the
    // means a window's must be within to be below it
    const i16* wm = px == mtpx_ ? mtwm_ : nullptr;
    u64 lb = 0;
    int mlo = -32768, mhi = 32767;
    auto bounds = [&] {
      if (best == lb) return;
      lb = best;
      if (best >> 50) {
        mlo = -32768, mhi = 32767;
        return;
      }
      const u64 v = best * 64;
      u64 r = mt_isqrt(v);
      if (r * r < v) r++;
      i64 lo = (sb - (i64)r + 33) >> 6, hi = (sb + (i64)r + 31) >> 6;
      if (lo < -32768) lo = -32768;
      if (hi > 32767) hi = 32767;
      if (lo > hi) lo = 32767, hi = -32768;
      mlo = (int)lo, mhi = (int)hi;
    };
    auto row = [&](int yy) {
      // (best 0: an exact window found, none can be below it)
      if (!best) return;
      int xhi = yy + 8 <= by * 8 ? W - 8 : bx * 8 - 8;
      if (xhi > bx * 8 + XR) xhi = bx * 8 + XR;
      const i16* wr = wm ? wm + (sz)yy * (sz)W : nullptr;
      if (wr) bounds();
      if (X16 && yy < by * 8 - kIbcNF) {
        // (xs[i] <= xhi: the rows' xhi is W - 8 or bx * 8 + XR, xs
        // within both)
#ifdef PJPG_AVX2
        if (sm) {
          // (in xs's order eight windows' first row at once, then, where any
          // is below best, their second, xs made a multiple of eight long with
          // its first (which put() then takes for one in its list, or is not
          // below best, as it was not); of each eight those below best as it
          // was, then each of them in turn as best is: as one at a time. The
          // means not tested first, four windows' first two rows at once and
          // those below best found at once: code compressed in 19 % less time;
          // eight windows' first row before their second, 8 % less)
          int t = nxs;
          for (; t & 7; t++) xs[t] = xs[0];
          const i16 *r0 = px + (sz)(yy + ro[0]) * (sz)W, *r1 = px + (sz)(yy + ro[1]) * (sz)W;
          const __m256i b0 = _mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)bq)), b1 = _mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)(bq + 8)));
          __m256i bt = mt_ibt(best);
          for (t = 0; t < nxs; t += 8) {
            alignas(32) u32 s2[8];
            int mk = mt_issd8(r0, b0, xs + t, bt, _mm256_setzero_si256(), s2);
            if (!mk) continue;
            mk &= mt_issd8(r1, b1, xs + t, bt, _mm256_load_si256((const __m256i*)s2), s2);
            while (mk) {
              const int u = __builtin_ctz((u32)mk);
              mk &= mk - 1;
              if (s2[u] >= best) continue;
              const int x = xs[t + u];
              const u64 s = mt_issd2r(px, bq, x, yy, W, best, ro, s2[u]);
              if (s < best) {
                put(s, x, yy);
                if (!best) return;
                bt = mt_ibt(best);
              }
            }
          }
          return;
        }
#endif
        int lo = mlo;
        u32 sp = (u32)(mhi - mlo);
        int i = 0;
        if (wr) {
          // (those within the means, 32 windows' at a time, without a branch;
          // then taken in turn in xs's order, as one at a time)
          int cb[32];
          while (i < nxs) {
            const int e = i + 32 < nxs ? i + 32 : nxs;
            int n = 0;
            for (; i < e; i++) {
              const int x = xs[i];
              cb[n] = x, n += (u32)(wr[x] - lo) <= sp;
            }
            for (int t = 0; t < n; t++) {
              const int x = cb[t];
              const u64 s = mt_issd(px, bp, x, yy, W, best, ro);
              if (s < best) {
                put(s, x, yy);
                if (!best) return;
                bounds(), lo = mlo, sp = (u32)(mhi - mlo);
              }
            }
          }
        }
        for (; i < nxs; i++) {
          const int x = xs[i];
          if (wr && (u32)(wr[x] - lo) > sp) continue;
          const u64 s = mt_issd(px, bp, x, yy, W, best, ro);
          if (s < best) {
            put(s, x, yy);
            if (wr) bounds(), lo = mlo, sp = (u32)(mhi - mlo);
          }
        }
        return;
      }
      if (xhi < xlo) return;
      // (each window's error as best was at the row's start, then each
      // taken in turn as best is now: as one at a time)
      const int ng = mt_irow(px, bp, bw, xlo, xhi, yy, W, best, ro, ev, wr, mlo, mhi, gk, sm);
      for (int g = 0; g < ng; g++)
        if (gk[g])
          for (int xx = xlo + 16 * g; xx < xlo + 16 * g + 16; xx++)
            if (ev[xx] < best) put(ev[xx], xx, yy);
      for (int xx = xlo + 16 * ng; xx <= xhi; xx++)
        if (ev[xx] < best) put(ev[xx], xx, yy);
    };
    for (int i = 0; i < ns; i++) put(mt_issd(px, bp, seed[2 * i], seed[2 * i + 1], W, ~(u64)0, ro), seed[2 * i], seed[2 * i + 1]);
    const int ylo = by * 8 - band > 0 ? by * 8 - band : 0;
    int done[4], nd = 0;
    auto rowok = [&](int yy) {
      if (yy < 0 || yy > by * 8) return false;
      if (yy >= ylo) return true;
      int k, r;
      return P16 && mt_ipm(by * 8 - yy, P16, 1, k, r) && r >= -1 && r <= 1;
    };
    auto isdone = [&](int yy) {
      for (int i = 0; i < nd; i++)
        if (done[i] == yy) return true;
      return false;
    };
    if (px == mtpx_)
      for (int i = 0; i < 4 && (!kn || ks[0]); i++)
        if (rowok(by * 8 + mtdy_[i]) && !isdone(by * 8 + mtdy_[i])) row(by * 8 + mtdy_[i]), done[nd++] = by * 8 + mtdy_[i];
    if (!kn || ks[0])
      for (int yy = by * 8; yy >= ylo; yy--)
        if (!isdone(yy)) row(yy);
    if (P16 && (!kn || ks[0]))
      for (int k = 1;; k++) {
        const int c = by * 8 - ((k * P16 + 8) >> 4);
        if (c + 1 < 0) break;
        for (int r = -1; r <= 1; r++)
          if (c + r >= 0 && c + r < ylo && !isdone(c + r)) row(c + r);
      }
    mtkn_ = 0;
    for (int i = 0; i < kn; i++) {
      short cb[64];
      mt_iblock(kx[i], ky[i], cb, px, pc);
      mtkx_[mtkn_] = kx[i], mtky_[mtkn_] = ky[i], mtkd_[mtkn_++] = mt_idist(cur, cb);
      if (!ks[i]) break;
    }
    return kn ? ks[0] : ~(u64)0;
  }
  // (the compressor's) a plane's text lines' pitch in 1/16 pixel, from its pixel rows' activity (the sum
  // of their pixels' differences from the one before): of those 8 to 64 pixels, by their rows'
  // correlation at their multiples up to 200, the best of those to 1/8 above the least whose is 7/8 of
  // the best's or more; 0 where the best's is below 1/4
  static int mt_ipitch(const i16* px, sz W, sz H) {
    if (H < 64 || W < 16) return 0;
    i64* a = (i64*)malloc((size_t)H * sizeof(i64));
    if (!a) err_raise("out of memory: the offsets' trial");
    i64 m = 0;
    for (sz y = 0; y < H; y++) {
      const i16* r = px + y * W;
      i64 s = 0;
      for (sz x = 1; x < W; x++) s += q_abs((i32)r[x] - r[x - 1]);
      a[y] = s * 16 / (i64)W, m += a[y];
    }
    m /= (i64)H;
    i64 c0 = 0;
    for (sz y = 0; y < H; y++) a[y] -= m, c0 += a[y] * a[y];
    c0 /= (i64)H;
    const int Lm = H / 2 < 200 ? (int)(H / 2) : 200;
    i64 cn[201];
    for (int L = 1; L <= Lm; L++) {
      i64 s = 0;
      for (sz y = 0; y + (sz)L < H; y++) s += a[y] * a[y + L];
      s /= (i64)(H - (sz)L);
      cn[L] = c0 > 0 ? s * 4096 / c0 : 0;
    }
    free(a);
    if (c0 <= 0) return 0;
    i64 sc[1025], best = 0;
    for (int p = 128; p <= 1024; p++) {
      i64 s = 0, n = 0;
      for (int k = 1; ((k * p + 8) >> 4) <= Lm; k++) s += cn[(k * p + 8) >> 4], n++;
      sc[p] = n ? s / n : 0;
      if (sc[p] > best) best = sc[p];
    }
    if (best < 1024) return 0;
    for (int p = 128; p <= 1024; p++)
      if (sc[p] * 8 >= best * 7) {
        int bp = p;
        for (int q = p; q <= p + p / 8 && q <= 1024; q++)
          if (sc[q] > sc[bp]) bp = q;
        return bp;
      }
    return 0;
  }
  // (the compressor's) whether plane c takes offsets, kCtlVi's value: of its blocks of AC distance 8 or
  // more from none, 1/1024 of the plane apart, up to 256 whose nearest window in the 64 rows above,
  // 512 pixels to each side, is not theirs exactly: where there are 16 or more and 1/2 of them or more
  // are within 5/16 of their distance from it (of eight drawn images 762 thousandths or more, of a
  // Motion JPEG clip's frames 340 at most, of photographs 275; at 300, the clip 461 bytes larger), the
  // line pitch (mt_ipitch(), but 0 where fewer than 8 of them are a row or more above or fewer than
  // half of those within a row of its multiples), else 1; and px16, kCtlVx's: the characters' pitch,
  // the one of 6 to 32 pixels that most of their columns' offsets are within a pixel of its multiples,
  // beyond the share that would by chance, where 4/5 of 64 or more are. (And where the same holds of
  // those of them whose AC values times their steps add up to kIbcD or more: the chroma planes of
  // frames of a video game, 3840x2160 at quality 90, took offsets, the windows near their blocks near
  // enough, and were 5 to 12 % larger, the offsets 68 KB of one of them. Of the blocks sampled, the
  // median of those sums 48 to 70 there, drawn images' 960 to 3170 at quality 15 to 95, their
  // distances 11 to 16 and 170 to 780. The frames now the same as before version 88 or smaller, and
  // the 478 files and 45 drawn images the same. Distance 48 or more, not the sums: drawn images at
  // quality 15 and 20 took no offsets, 13 to 19 % larger.)
  int mt_itrial(int c, int& px16) {
    px16 = 0;
    const JPlane& P = pl[c];
    const sz nb = (sz)P.w * (sz)P.h, W = (sz)P.w * 8;
    if (nb < 64) return 0;
    i16* px = (i16*)calloc(nb * 64, sizeof(i16));
    int* hy = (int*)malloc(256 * sizeof(int));
    int* hx = (int*)malloc(256 * sizeof(int));
    if (!px || !hy || !hx) err_raise("out of memory: the offsets' trial");
    mt_ipix(c, px);
    int pm = 0;
    for (sz i = 0; i < nb * 64; i++) pm = q_max<int>(pm, q_abs((int)px[i]));
    const sz step = nb / 1024 > 1 ? nb / 1024 : 1;
    int n = 0, g = 0, nh = 0, nx = 0, nd = 0, gd = 0;
    for (sz bi = step / 2; bi < nb && n < 256; bi += step) {
      const short* s = P.coef + bi * 64;
      const i64 d0 = mt_idist(s, nullptr);
      if (d0 < 8) continue;
      const int bx = (int)(bi % P.w), by = (int)(bi / P.w);
      if (!mt_isearch(s, c, px, pm, bx, by, 64, 0, 0, 1, 512, nullptr, 0) || !mtkn_) continue;
      n++;
      i64 dq = 0;
      for (int k = 1; k < 64; k++) dq += (i64)q_abs((i32)s[k]) * P.q[k];
      if (dq >= kIbcD) nd++, gd += 16 * mtkd_[0] < kIbcT * d0;
      if (16 * mtkd_[0] < kIbcT * d0) {
        g++;
        if (mtky_[0] != by * 8) hy[nh++] = by * 8 - mtky_[0];
        hx[nx++] = q_abs(mtkx_[0] - bx * 8);
      }
    }
    int p16 = 0;
    const bool on = n >= 16 && g * 2 >= n && nd >= 16 && gd * 2 >= nd;
    if (on) {
      p16 = mt_ipitch(px, W, (sz)P.h * 8);
      int e = 0;
      for (int i = 0; i < nh && p16; i++) {
        int k, r;
        e += mt_ipm(hy[i], p16, 1, k, r) && r >= -1 && r <= 1;
      }
      if (nh < 8 || e * 2 < nh) p16 = 0;
      i64 bs = 0;
      int be = 0;
      for (int q = 96; q <= 512 && nx >= 64; q++) {
        int e2 = 0;
        for (int i = 0; i < nx; i++) {
          int k, r;
          mt_ipm(hx[i], q, 0, k, r);
          e2 += r >= -1 && r <= 1;
        }
        const i64 s2 = ((i64)e2 * q - 48 * (i64)nx) * 1024 / q;
        if (s2 > bs) bs = s2, px16 = q, be = e2;
      }
      if (be * 5 < nx * 4) px16 = 0;
    }
    free(px), free(hy), free(hx);
    return on ? (p16 ? p16 : 1) : 0;
  }
  // a block's offset, its candidate (mtib_) where it takes one; (version
  // 89) hasc: the keys found it a candidate (mtc_), which the window takes
  // the place of where it takes one, its flag by how that was found (mtk_)
  // and its nonzero AC values (none, below 8, more) too. (The compressor's:
  // the windows as for a block with no candidate, the key's block's own
  // too, of them that of least cost where it is below the candidate's
  // distance in sixteenths and 128 more; none where the candidate is the
  // block's. Eight drawn images 27.6 % smaller than where only a block
  // with no candidate takes one; the window taken wherever it is below the
  // candidate's distance, not only within 5/16 of the block's from none:
  // 0.7 % larger; within 4/16 or 6/16, larger; wherever one is, 0.03 %
  // larger, only below the candidate's distance 0.27 %; the flag by the
  // blocks to the left and above alone 0.19 %, by how the candidate was
  // found too 0.05 %; mtk_ 5 for such a window 0.16 %; the left and above
  // blocks' offsets' windows for a block of distance below 3 from none
  // 0.9 %; for a block with a candidate, the search's rows above 8 or 16,
  // not 24: 0.14 % larger, the text at 75 compressed 10 to 14 % faster,
  // code no faster; 512 pixels to each side 1.3 % larger. The windows at
  // the lines' and characters' pitch's multiples alone, then those next to
  // the 8 nearest: code compressed 1.9 times as fast, but 4.3 % larger,
  // with the rows next to the multiples 2.8 %, the columns 1.7 %; the rows
  // at the characters' pitch 16 windows at a time as at every column, then
  // those at it taken: the same, code 23 % slower; the lines up to 64
  // above, not to the top: the same, up to 32 0.3 % larger, 16 4.6 %)
  void mt_ibc(const short* cur, int bx, int by, bool hasc) {
    const JPlane& P = pl[mtpl_];
    const int W = P.w * 8;
    const sz bi = (sz)by * (sz)P.w + (sz)bx, ba = bi - (sz)P.w;
    const int ul = bx ? mtiu_[bi - 1] : 0, ua = by ? mtiu_[ba] : 0;
    const int lx0 = ul ? bx * 8 + mtio_[2 * (bi - 1)] : 0, ly0 = ul ? by * 8 + mtio_[2 * (bi - 1) + 1] : 0;
    const int ax0 = ua ? bx * 8 + mtio_[2 * ba] : 0, ay0 = ua ? by * 8 + mtio_[2 * ba + 1] : 0;
    const bool lok = ul && mt_iok(lx0, ly0, bx, by, W);
    const bool aok = ua && mt_iok(ax0, ay0, bx, by, W) && !(lok && ax0 == lx0 && ay0 == ly0);
    // (version 91, a chroma plane of the luma's size where the luma's
    // offsets are kept: whether the luma's block took one, its window,
    // and whether that is valid and neither the left's nor the above's)
    const int ru = mtru_ && mtpl_ && P.w == pl[0].w && P.h == pl[0].h ? mtru_[bi] : 0;
    const int rx0 = ru ? bx * 8 + mtro_[2 * bi] : 0, ry0 = ru ? by * 8 + mtro_[2 * bi + 1] : 0;
    const bool rok = ru && mt_iok(rx0, ry0, bx, by, W) && !(lok && rx0 == lx0 && ry0 == ly0) &&
                     !(aok && rx0 == ax0 && ry0 == ay0);
    int use = 0, same = 0, sama = 0, x0 = 0, y0 = 0, isr = 0;
    if (ENC) {
      // (the compressor's) the windows of the left block's offset, the
      // block above's, the last eight offsets taken and those nearest
      // (mt_isearch(): the 24 rows above the block and the rows of lines up
      // to the plane's top, or the 64 rows above where no pitch is known;
      // 1024 pixels to each side), within 5/16 of the block's distance from
      // none; of them the least in sixteenths of their distance and 1/4 of
      // a guess of their offset's bits. (The rows above alone, no lines'
      // pitch: eight drawn images 5.9 % larger, 128 rows 3.4 %, 256 1.4 %
      // and code75.jpg compressed in 1.7 times the time, 400 0.62 % and 2.2
      // times; 512 pixels to each side 0.32 % larger, 15 % faster, 256
      // 1.4 % larger; the nearest window alone, not that of the 16 nearest
      // by their coefficients' distance: 1.5 % larger; the lines' rows at
      // every column, not at the characters' pitch, 0.25 % larger and 46 %
      // slower; by distance alone 0.11 % larger, by distance and 1/2 a bit
      // 0.18 %)
      i64 d0 = mt_idist(cur, nullptr);
      const i64 dK = hasc ? mt_idist(cur, mtc_) : 0;
      if (mtkv_) d0 = q_min<i64>(d0, mt_idist(cur, mtkv_));
      i64 dL = (i64)1 << 40, dU = (i64)1 << 40, dR = (i64)1 << 40;
      mtkn_ = 0;
      if (d0 >= 3 && (!hasc || dK)) {
        int sd[22], ns = 0;
        if (lok) sd[2 * ns] = lx0, sd[2 * ns + 1] = ly0, ns++;
        if (ua && mt_iok(ax0, ay0, bx, by, W)) sd[2 * ns] = ax0, sd[2 * ns + 1] = ay0, ns++;
        for (int i = 0; i < mtmn_; i++) {
          const int ax = bx * 8 + mtmo_[2 * i], ay = by * 8 + mtmo_[2 * i + 1];
          if (mt_iok(ax, ay, bx, by, W)) sd[2 * ns] = ax, sd[2 * ns + 1] = ay, ns++;
        }
        if (hasc && mtc_ >= P.coef && mtc_ < P.coef + (sz)P.w * P.h * 64) {
          const sz kb = (sz)(mtc_ - P.coef) / 64;
          const int ax = (int)(kb % (sz)P.w) * 8, ay = (int)(kb / (sz)P.w) * 8;
          if (mt_iok(ax, ay, bx, by, W)) sd[2 * ns] = ax, sd[2 * ns + 1] = ay, ns++;
        }
        mt_isearch(cur, mtpl_, mtpx_, mtpm_, bx, by, mtP16_ ? 24 : 64, mtP16_, mtX16_, kIbcK, 1024, sd, ns);
        short cl[64];
        if (lok) mt_iblock(lx0, ly0, cl), dL = mt_idist(cur, cl);
        if (aok) mt_iblock(ax0, ay0, cl), dU = mt_idist(cur, cl);
        if (rok) mt_iblock(rx0, ry0, cl), dR = mt_idist(cur, cl);
      }
      const int bw = 32 - __builtin_clz((u32)(W - 8) | 1u);
      auto obits = [&](int cx, int cy) -> int {
        int b = 0, i = 0, k, r;
        while (i < 4 && mtdy_[i] != cy - by * 8) i++;
        if (i < 4)
          b += i + 1;
        else
          b += mtP16_ && mt_ipm(by * 8 - cy, mtP16_, 1, k, r) ? 6 : 1 + (32 - __builtin_clz((u32)(by * 8) | 1u));
        if (mtX16_ && mt_ipm(q_abs(cx - bx * 8), mtX16_, 0, k, r))
          b += 2 + (32 - __builtin_clz((u32)(k + 1)));
        else
          b += mtX16_ ? 1 + bw : bw;
        return b + 2;
      };
      // (version 91, the luma's where its chroma reads its offsets: kIbcB
      // sixteenths less for a window whose chroma's is near enough the
      // chroma block's to be taken)
      const short* cc = mtcx_ ? pl[mtcc_].coef + bi * 64 : nullptr;
      const i64 dc0 = cc ? mt_idist(cc, nullptr) : 0;
      auto cbon = [&](int cx, int cy) -> i64 {
        if (!cc || dc0 < 3) return 0;
        short cl[64];
        mt_iblock(cx, cy, cl, mtcx_, mtcc_);
        return 16 * mt_idist(cc, cl) < kIbcT * dc0 ? kIbcB : 0;
      };
      i64 bs = (i64)1 << 60;
      int bk = -1;
      if (rok && 16 * dR < kIbcT * d0) bs = dR * 16 + 2, bk = 0;
      if (lok && 16 * dL < kIbcT * d0) {
        const i64 s = dL * 16 + 4 - cbon(lx0, ly0);
        if (s < bs) bs = s, bk = 1;
      }
      if (aok && 16 * dU < kIbcT * d0) {
        const i64 s = dU * 16 + 8 - cbon(ax0, ay0);
        if (s < bs) bs = s, bk = 2;
      }
      for (int i = 0; i < mtkn_; i++)
        if (16 * mtkd_[i] < kIbcT * d0) {
          const i64 s = mtkd_[i] * 16 + 4 * obits(mtkx_[i], mtky_[i]) - cbon(mtkx_[i], mtky_[i]);
          if (s < bs) bs = s, bk = 3 + i;
        }
      if (hasc && bs >= dK * 16 + 128) bk = -1;
      if (bk == 0) use = 1, x0 = rx0, y0 = ry0;
      else if (bk == 1) use = 1, x0 = lx0, y0 = ly0;
      else if (bk == 2) use = 1, x0 = ax0, y0 = ay0;
      else if (bk >= 3) use = 1, x0 = mtkx_[bk - 3], y0 = mtky_[bk - 3];
      isr = use && rok && x0 == rx0 && y0 == ry0;
      same = use && !isr && lok && x0 == lx0 && y0 == ly0;
      sama = use && !isr && !same && aok && x0 == ax0 && y0 == ay0;
    }
    int uc = ul * 2 + ua;
    if (hasc) {
      int d = 0;
      for (int i = 1; i < 64; i++) d += mtc_[i] != 0;
      uc += 212 + (mtk_ & 3) * 12 + (d == 0 ? 0 : d < 8 ? 4 : 8);
    }
    if (!mt_bit(mti_[uc + (ru ? 260 : 0)], use)) return;
    if (rok) isr = mt_bit(mti_[520 + lok + 2 * aok], ENC && isr);
    if (!isr && lok) same = mt_bit(mti_[4 + ua], ENC && same);
    if (!isr && !same && aok) sama = mt_bit(mti_[6 + ul], ENC && sama);
    if (isr)
      x0 = rx0, y0 = ry0;
    else if (same)
      x0 = lx0, y0 = ly0;
    else if (sama)
      x0 = ax0, y0 = ay0;
    else {
      int di = 4, k = 0, r = 0;
      if (ENC)
        for (int i = 0; i < 4; i++)
          if (mtdy_[i] == y0 - by * 8) {
            di = i;
            break;
          }
      int j = 0;
      while (j < 4 && mt_bit(mti_[8 + j], ENC && j < di)) j++;
      int dy = 0;
      if (j < 4)
        dy = mtdy_[j];
      else {
        int ad = ENC ? by * 8 - y0 : 0, pf = 0;
        if (mtP16_) {
          if (ENC) pf = mt_ipm(ad, mtP16_, 1, k, r);
          pf = mt_bit(mti_[12], pf);
        }
        if (pf)
          ad = mt_ipc(128, (by * 8 * 16 + mtP16_ / 2) / mtP16_ + 2, mtP16_, k, r);
        else
          ad = mt_ibits(32, 32 - __builtin_clz((u32)(by * 8) | 1u), ad);
        dy = -ad;
      }
      for (j = j < 4 ? j : 3; j > 0; j--) mtdy_[j] = mtdy_[j - 1];
      mtdy_[0] = dy, y0 = by * 8 + dy;
      int pf = 0, sx = 0;
      if (mtX16_) {
        if (ENC) pf = mt_ipm(q_abs(x0 - bx * 8), mtX16_, 0, k, r), sx = x0 < bx * 8;
        pf = mt_bit(mti_[13], pf);
      }
      if (pf) {
        const int a = mt_ipc(176, (W * 16 + mtX16_ / 2) / mtX16_ + 2, mtX16_, k, r);
        if (a < 0) err_raise("corrupt stream: a block's offset");
        if (a) sx = mt_bit(mti_[14], sx);
        x0 = bx * 8 + (sx ? -a : a);
      } else
        x0 = mt_ibits(64, 32 - __builtin_clz((u32)(W - 8) | 1u), ENC ? x0 : 0);
    }
    if (!mt_iok(x0, y0, bx, by, W)) err_raise("corrupt stream: a block's offset");
    mt_iblock(x0, y0, mtib_);
    mtiu_[bi] = 1, mtio_[2 * bi] = (i16)(x0 - bx * 8), mtio_[2 * bi + 1] = (i16)(y0 - by * 8);
    if (ENC) {
      int j = 0;
      while (j < mtmn_ && (mtmo_[2 * j] != x0 - bx * 8 || mtmo_[2 * j + 1] != y0 - by * 8)) j++;
      if (j == mtmn_ && mtmn_ < 8) mtmn_++;
      for (j = j < 8 ? j : 7; j > 0; j--) mtmo_[2 * j] = mtmo_[2 * j - 2], mtmo_[2 * j + 1] = mtmo_[2 * j - 1];
      mtmo_[0] = x0 - bx * 8, mtmo_[1] = y0 - by * 8;
    }
    mtc_ = mtib_, mtk_ = 4, mtrun_ = mtmiss_ = 0, mtis_ = true;
  }
  // (version 103) a plane whose blocks take the flag whether each is the
  // kept block: the flags of the row above taken as 1 at its first row, the
  // counters starting at 9/10 1
  void kb_open(int c) {
    const sz w = (sz)pl[c].w;
    if (!(kbr_ = (u8*)malloc(w + 1))) err_raise("out of memory: the kept blocks' flags");
    memset(kbr_, 1, w + 1);
    for (auto& k : kbb_) k[0] = k[1] = 58982;
  }
  // (version 103) the flag, before the block's symbols, of a block coded
  // whole: whether it is the kept block kv (and then its symbols are not
  // coded, as a candidate's whole, mt_bflag()), in the context of the
  // flags of the block to the left, above and above to the right (the one
  // above where there is none) and of whether the kept block has no
  // nonzero AC value, 1 to 7 or more
  bool kb_flag(short* cur, int bx, int w, bool whole, const short* kv) {
    mt_fin();
    if (!whole) {
      kbr_[bx] = 0;
      return false;
    }
    cstage(STG_MT);
    this->rco_->tc_syms[STG_MT]++;
    int d = 0;
    for (int i = 1; i < 64; i++) d += kv[i] != 0;
    const int a = kbr_[bx], l = bx ? kbr_[bx - 1] : a, ar = bx + 1 < w ? kbr_[bx + 1] : a;
    const int k = (d == 0 ? 0 : d < 8 ? 8 : 16) + l + 2 * a + 4 * ar;
    const int b = mt_bit(kbb_[k], ENC && !memcmp(cur, kv, 64 * sizeof *cur));
    kbr_[bx] = (u8)b;
    if (!b) return false;
    if (!ENC) memcpy(cur, kv, 64 * sizeof *cur);
    mtcp_ = true;
    if (mth_) mtc_ = kv, mtbk_ = -1;
    return true;
  }
  // (the compressor's) whether a plane's blocks take the flag: where the
  // flags would take fewer bits (coded as kb_flag() would, every block
  // taken as coded whole) than a guess of what the blocks that are the kept
  // ones take without them, kKbNz/65536 bits a nonzero coefficient of one
  // of two or more, kKbFlat of one of fewer (the kept blocks moved, each
  // row of them made as it is coded, tmp_row())
  static const u64 kKbNz = 19661, kKbFlat = 3277;
  bool kb_pick(int c) {
    const JPlane& p = pl[c];
    const int w = p.w;
    u8* fr = (u8*)mem_alloc((sz)w + 1);
    memset(fr, 1, (sz)w + 1);
    u16 kc[24][2];
    for (auto& k : kc) k[0] = k[1] = 58982;
    u64 fb = 0, sb = 0;
    for (int by = 0; by < p.h; by++) {
      if (p.prow) tmp_row(c, by);
      const short* kr = p.prow ? p.prev : p.prev + (sz)by * w * 64;
      const short* f = p.coef + (sz)by * w * 64;
      for (int bx = 0; bx < w; bx++) {
        const short* kv = kr + (sz)bx * 64;
        const int e = !memcmp(f + (sz)bx * 64, kv, 64 * sizeof(short));
        int d = 0;
        for (int i = 1; i < 64; i++) d += kv[i] != 0;
        const int a = fr[bx], l = bx ? fr[bx - 1] : a, ar = bx + 1 < w ? fr[bx + 1] : a;
        u16* k = kc[(d == 0 ? 0 : d < 8 ? 8 : 16) + l + 2 * a + 4 * ar];
        const u32 p1 = ((u32)k[0] + k[1]) >> 1, p12 = q_clamp<u32>((65536 - p1) >> 1, 64, 32704) >> 3;
        fb += pj_cost12[e ? 4096 - p12 : p12];
        mt_learn(k, e);
        fr[bx] = (u8)e;
        if (e) {
          const int n = d + (kv[0] != 0);
          sb += n >= 2 ? kKbNz * (u64)n : kKbFlat;
        }
      }
    }
    mem_free(fr);
    return sb > fb;
  }
  // (version 87) the block flag, before the block's symbols: where the
  // plane takes the match model, the block is coded whole (AC and DC) and
  // its candidate has eight nonzero AC values or more, coded where its
  // context's (mt_cctx()) counters' mean is 1/32 or more 1 (they start at
  // 1/8), and where it is 1 the block is its candidate's (mtcp_); where it
  // is not coded, the context and the candidate kept for whether the block
  // was its candidate's to be learnt (mt_post()). (Of one nonzero AC value
  // or more: eight screenshots 0.01 % smaller, but a DICOM clip 0.04 % and
  // a Motion JPEG clip 0.28 % larger. Coded wherever there is such a
  // candidate, the counters starting at 1/2: the screenshots 0.02 %
  // smaller, the DICOM clip, its 113 planes' flags each started again,
  // 0.05 % and the Motion JPEG clip 0.12 % larger. Starting at 1/64, a
  // context's first coded after a block of it was its candidate's: the
  // screenshots 0.12 % larger; at 1/4, 0.02 % smaller, the DICOM clip
  // 0.01 % larger.) (Version 88: a block with no candidate, coded whole,
  // first takes an offset's window where the plane takes offsets and it
  // codes one, mt_ibc(); the flag is coded for it too: eight drawn images
  // 0.09 % smaller; version 89: a block with a candidate too, in its place)
  void mt_bflag(short* cur, int bx, int by, int w, bool whole) {
    mt_fin();
    mtcp_ = false, mtbk_ = -1;
    // (-v: the offsets and this flag a stage of their own, "block copies",
    // a symbol a block; before, the stage of the block before's last)
    cstage(STG_MT);
    const bool off = whole && mtpx_;
    if (off) mt_ibc(cur, bx, by, mtc_ != nullptr);
    this->rco_->tc_syms[STG_MT] += off;
    if (!mtc_ || !whole) return;
    int d = 0;
    for (int i = 1; i < 64; i++) d += mtc_[i] != 0;
    if (d < 8) return;
    const int k = mt_cctx(bx, by, w);
    if (((u32)mtbf_[k][0] + mtbf_[k][1]) >> 1 >= 2048) {
      this->rco_->tc_syms[STG_MT] += !off;
      mtcp_ = mt_bit(mtbf_[k], ENC && !memcmp(mtc_, cur, 64 * sizeof *cur));
      if (!ENC && mtcp_) memcpy(cur, mtc_, 64 * sizeof *cur);
    } else
      mtbk_ = k, mtb0_ = mtc_;
  }
  void vh_make() {
    vh_ = (u32*)calloc((sz)4 * 64 * JH_N + (sz)4 * JD_N, sizeof(u32));
    if (!vh_) err_raise("out of memory: the values' histograms");
    memset(vhq_, 0, sizeof vhq_);  // (no step is 0: a component not in this part is started again at its first)
    for (int c = 0; c < npl && c < 4; c++) memcpy(vhq_[c], pl[c].q, sizeof vhq_[c]);
  }
  // (version 83) the histograms for this part's planes: a component's
  // started again where its steps are not those they were started with
  // (each part's own: 0.08 % more of 52 files, the frames of a clip
  // learning theirs again)
  void vh_open() {
    if (!vh_) return;
    for (int c = 0; c < npl && c < 4; c++)
      if (memcmp(vhq_[c], pl[c].q, sizeof vhq_[c])) {
        memset(vh(c, 0), 0, (sz)64 * JH_N * sizeof(u32));
        memset(vd(c), 0, (sz)JD_N * sizeof(u32));
        memcpy(vhq_[c], pl[c].q, sizeof vhq_[c]);
      }
  }
  void img_clear() {
    planes_end();
    npl = 0;
    for (int c = 0; c < 4; c++) pl[c] = JPlane{}, kp[c] = nullptr, scl[c].Init(), mvpx[c] = nullptr, mvtag[c] = nullptr, mvrow[c] = nullptr;
    kp_nc = 0, kp_mode = 0, kp_tr = false, kph_on_ = false, sc_on = ks_on = false, lm_v = nullptr, lm_on = lm_pk = false, tcon_ = false;
  }

  // --- the part's planes
  // a state's part of a part of total blocks (planes_open(); version 77,
  // the chroma planes' state's too): its fits, its tables' rows, their pages
  void state_open(u64 total, u64 all = 0) {
    // (version 60: a part of 16 times the blocks of the one before or more
    // starts the fits' sums again from their weights, as the first part
    // from the table's: those the small part left weigh as much as a large
    // part's first blocks would, a small image's before a photograph 1.5 %
    // of it; PLAN.md section 16)
    if (fits_on && total >= 16 * fits_prev) {
      for (auto& f : ls) f.reprime(1 << 11);
      for (auto& f : els) f.reprime(1 << 10);
      for (auto& f : dls) f.reprime(1 << 10);
    }
    fits_prev = total;
    if (!fits_on) fits_init();
    state_caps(total, all);
  }
  // its tables' rows for total blocks (at most half of all's, if all), and
  // their pages (state_open(); code_planes(), a part not split after all)
  void state_caps(u64 total, u64 all) {
    auto bits = [](u64 n) {
      const int b = 64 - __builtin_clzll(n ? n : 1) + PJ_CAPD;
      return b < PJ_CAPMIN ? PJ_CAPMIN : b > 16 ? 16 : b;
    };
    int b = bits(total);
    // (version 77: a split part's two states, each by its own blocks and
    // at most half the size the whole part's would take: an 8 MP 4:4:4
    // photograph's peak 292 MB by their own, 224 so, version 76's 201;
    // its archive 0.007 % larger)
    if (all && b > bits(all) - 1) b = q_max(bits(all) - 1, PJ_CAPMIN);
    if (b > capb) {
      capb = b, this->v_ac.cap(b), this->v_ed.cap(b), this->v_dc.cap(b);
      this->v_ah.cap(b), this->v_eh.cap(b), this->v_dh.cap(b);
    }
    if (total >= kHugeMin) this->vhuge();
  }
  template <class JI>
  void planes_open(const JI& ji, short** coef) {
    npl = ji.nc;
    // the tables' size from the image's (as komla-jpeg; a cut image's from
    // the blocks its scans reached), never shrinking
    u64 total = 0;
    for (int c = 0; c < npl; c++) total += ji.reached(c);
    img_total_ = total;
    // (version 77: a part split, kSplitMin, by this state's luma and its
    // chroma state's blocks; split_planes())
    u64 cb = 0;
    for (int c = 1; c < npl; c++) cb += (u64)ji.pw[c] * (u64)ji.ph[c];
    split_ = npl > 1 && cb >= split_min();
    img_luma_ = ji.reached(0);
    img_cb_ = npl > 1 ? ji.reached(1) : 0;
    state_open(split_ ? img_luma_ : total, split_ ? total : 0);
    for (int c = 0; c < npl; c++) {
      JPlane& p = pl[c];
      p.w = ji.pw[c], p.h = ji.ph[c];
      // (a coefficient coded shifted right by sh: its step 2^sh times larger)
      for (int k = 0; k < 64; k++) p.q[k] = (ji.q[c][k] > 0 ? ji.q[c][k] : 1) << ji.sh[c][k], p.qm[k] = j_divm((u32)p.q[k]);
      p.luma = c == 0;
      p.sx = ji.hs[0] / ji.hs[c] > 1 ? ji.hs[0] / ji.hs[c] : 1;
      p.sy = ji.vs[0] / ji.vs[c] > 1 ? ji.vs[0] / ji.vs[c] : 1;
      p.dc_coded = ji.dc_coded[c], p.ac_coded = ji.ac_coded[c];
      p.dc_w = ji.dc_w(c) < p.w ? ji.dc_w(c) : p.w;
      p.dc_h = ji.dc_h(c) < p.h ? ji.dc_h(c) : p.h;
      p.ac_w = ji.ac_w(c) < p.w ? ji.ac_w(c) : p.w;
      p.ac_h = ji.ac_h(c) < p.h ? ji.ac_h(c) : p.h;
      p.cut_on = ji.cut, p.cut_inter = ji.cut_inter, p.cut_dc = ji.cut_dc[c], p.cut_ac = ji.cut_ac[c];
      p.cut_tr = ji.tr;  // (the cut scan's as stored: ji's sizes and sampling transposed back)
      if (ji.tr) p.cut_hs = ji.vs[c], p.cut_vs = ji.hs[c], p.cut_mx = ji.vs[c] ? ji.ph[c] / ji.vs[c] : 0, p.cut_bw = ji.bh[c];
      else p.cut_hs = ji.hs[c], p.cut_vs = ji.vs[c], p.cut_mx = ji.hs[c] ? ji.pw[c] / ji.hs[c] : 0, p.cut_bw = ji.bw[c];
      p.cut_k = ji.cut_mcus;
      p.gdead = ji.gdead[c];
      p.coef = coef[c];
      sz n = (sz)p.w * p.h, r = ((sz)p.w + 1) * 2;
      p.nz77 = (u8*)mem_alloc(n);
      memset(p.nz77, 0, n);
      p.border = (i16(*)[32])mem_alloc(r * sizeof *p.border);
      p.dcres = (i16*)mem_alloc(r * sizeof *p.dcres);
      p.eerr = (u8(*)[14])mem_alloc(r * sizeof *p.eerr);
      p.mask = (u64*)mem_alloc(r * sizeof *p.mask);
      p.act = (u16*)mem_alloc(r * sizeof *p.act);
      p.cfl = (i64(*)[4])mem_alloc(r * sizeof *p.cfl);
      memset(p.border, 0, r * sizeof *p.border), memset(p.dcres, 0, r * sizeof *p.dcres);
      memset(p.eerr, 0, r * sizeof *p.eerr), memset(p.mask, 0, r * sizeof *p.mask);
      memset(p.act, 0, r * sizeof *p.act), memset(p.cfl, 0, r * sizeof *p.cfl);
      p.lerr = (JLocErr*)mem_alloc(r * sizeof *p.lerr), memset(p.lerr, 0, r * sizeof *p.lerr);
      p.dpx = (i16(*)[64])mem_alloc(r * sizeof *p.dpx), p.dpt = (const short**)mem_alloc(r * sizeof *p.dpt);
      memset(p.dpt, 0, r * sizeof *p.dpt);
      p.l51 = total >= kL51Min;
      p.top = p.lft = p.tlc = p.trc = nullptr, p.tnz = p.lnz = nullptr, p.tlnz = p.trnz = 0;
      p.lside = nullptr, p.rsv = nullptr, p.prev = nullptr, p.prow = false;
    }
    if (pg_ && pg_->first()) {  // (the part's first image)
      u64 g = 0;
      for (int c = 0; ENC && c < npl; c++)
        for (int by = 0; by < pl[c].h; by += kPgRow) g += pg_guess(pl[c], by) * (u64)q_min((int)kPgRow, pl[c].h - by);
      pg_->image(total, g);
    }
    vh_open();
  }
  void planes_close() {
    for (int c = 0; c < npl; c++) {
      JPlane& p = pl[c];
      mem_free(p.nz77), mem_free(p.border), mem_free(p.dcres), mem_free(p.eerr);
      mem_free(p.mask), mem_free(p.act), mem_free(p.cfl);
      if (p.lerr) mem_free(p.lerr);
      mem_free(p.dpx), mem_free(p.dpt);
      if (p.rsv) mem_free(p.rsv);
    }
    npl = 0;
    mt_lfree();
  }

  // --- version 7: parts that continue earlier ones (strips and tiles of
  // one image, as a TIFF's). Each part's edges are kept (JEdge): its
  // bottom row, and while it is the latest, its right column; a part may
  // take the row above its first from a kept part (its distance coded, 0:
  // none), the column left of its first from the latest (1 or 0). The
  // compressor picks those whose pixels best continue the part's.
  static constexpr int kEdgeN = 1024;                 // the parts kept, at most
  static constexpr sz kEdgeBytes = (sz)8 << 20;       // their bytes (but the latest's)
  JEdge* edg;  // a ring: edg_n of them, the latest before edg_at
  int edg_n, edg_at;
  sz edg_bytes;
  JEdge& edge_rec(int d) { return edg[(edg_at - d + kEdgeN) % kEdgeN]; }
  void edge_free_col(JEdge& e) {
    for (int c = 0; c < e.nc; c++) {
      JEdgeC& x = e.c[c];
      if (!x.rc) continue;
      mem_free(x.rc), mem_free(x.rnz), mem_free(x.rs);
      sz b = (sz)x.h * (64 * sizeof(short) + 1 + sizeof(JSide));
      e.bytes -= b, edg_bytes -= b;
      x.rc = nullptr, x.rnz = nullptr, x.rs = nullptr;
    }
  }
  void edge_free(JEdge& e) {
    edge_free_col(e);
    for (int c = 0; c < e.nc; c++) mem_free(e.c[c].bc), mem_free(e.c[c].bnz), mem_free(e.c[c].bs);
    edg_bytes -= e.bytes;
    e.nc = 0, e.bytes = 0;
  }
  void edges_quit() {
    if (!edg) return;
    while (edg_n) edge_free(edge_rec(edg_n)), edg_n--;
    mem_free(edg);
    edg = nullptr;
  }
  // the part just coded, kept (its planes' right columns' side information
  // taken over)
  void edge_push(bool lst) {
    sz bytes = 0;
    for (int c = 0; c < npl; c++) {
      if (!pl[c].w || !pl[c].h || !pl[c].rsv) return;
      bytes += ((sz)pl[c].w + pl[c].h) * (64 * sizeof(short) + 1 + sizeof(JSide));
    }
    if (!edg) {
      edg = (JEdge*)mem_alloc(kEdgeN * sizeof(JEdge));
      memset(edg, 0, kEdgeN * sizeof(JEdge));
    }
    if (edg_n) edge_free_col(edge_rec(1));
    while (edg_n && (edg_n == kEdgeN || edg_bytes + bytes > kEdgeBytes)) edge_free(edge_rec(edg_n)), edg_n--;
    JEdge& e = edg[edg_at];
    e.nc = npl, e.lst = lst, e.bytes = bytes;
    for (int c = 0; c < npl; c++) {
      JPlane& p = pl[c];
      JEdgeC& x = e.c[c];
      x.w = p.w, x.h = p.h, x.sx = p.sx, x.sy = p.sy;
      memcpy(x.q, p.q, sizeof x.q);
      const sz w = (sz)p.w, h = (sz)p.h;
      x.bc = (short*)mem_alloc(w * 64 * sizeof(short));
      memcpy(x.bc, p.coef + (h - 1) * w * 64, w * 64 * sizeof(short));
      x.bnz = (u8*)mem_alloc(w);
      memcpy(x.bnz, p.nz77 + (h - 1) * w, w);
      x.bs = (JSide*)mem_alloc(w * sizeof(JSide));
      for (int bx = 0; bx < p.w; bx++) p.side_get(p.ri(bx, p.h - 1), x.bs[bx]);
      x.rc = (short*)mem_alloc(h * 64 * sizeof(short));
      x.rnz = (u8*)mem_alloc(h);
      for (sz by = 0; by < h; by++) {
        memcpy(x.rc + by * 64, p.coef + (by * w + w - 1) * 64, 64 * sizeof(short));
        x.rnz[by] = p.nz77[by * w + w - 1];
      }
      x.rs = p.rsv, p.rsv = nullptr;
    }
    edg_bytes += bytes;
    edg_at = (edg_at + 1) % kEdgeN, edg_n++;
  }
  // whether part e has this part's form: its components, their sampling
  // and quantization (with their shifts), and (wide) their widths or (high)
  // their heights
  bool edge_fits(const JEdge& e, bool wide, bool high) const {
    if (e.nc != npl) return false;
    for (int c = 0; c < npl; c++) {
      const JEdgeC& x = e.c[c];
      const JPlane& p = pl[c];
      if (x.sx != p.sx || x.sy != p.sy || (wide && x.w != p.w) || (high && (x.h != p.h || !x.rc))) return false;
    }
    for (int c = 0; c < npl; c++)
      if (memcmp(e.c[c].q, pl[c].q, sizeof pl[c].q)) return false;
    return true;
  }
  // the compressor's measure of how well a row (column) of 8n pixels
  // continues the part's first: the sum of their differences (once past
  // stop, some sum past it)
  static i64 edge_diff(const JSide* s, int n, int off, const i32* first, i64 stop) {
    i64 d = 0;
    for (int i = 0; i < n && d <= stop; i++)
      for (int k = 0; k < 8; k++) d += q_abs64((i64)s[i].border[off + k] - first[i * 8 + k]);
    return d;
  }
  // a part's first row and column taken from earlier parts, or not:
  // compressing, chosen and coded; decompressing, decoded
  void stitch_open() {
    int da = 0, dl = 0;
    bool any_a = false;
    for (int d = 1; d <= edg_n && !any_a; d++) any_a = edge_fits(edge_rec(d), true, false);
    const bool any_l = edg_n && edge_fits(edge_rec(1), false, true);
    if (!any_a && !any_l) return;
    if (ENC) stitch_pick(any_a, any_l, da, dl);
    if (any_a) {
      da = (int)this->ctl(kCtlStA, da);
      if (da < 0 || da > edg_n || (da && !edge_fits(edge_rec(da), true, false))) err_raise("corrupt stream: a part continuing part %d before it", da);
    }
    if (any_l) {
      dl = (int)this->ctl(kCtlStL, dl);
      if (dl < 0 || dl > 1) err_raise("corrupt stream: a part continuing its left by %d", dl);
    }
    const JEdge* ea = da ? &edge_rec(da) : nullptr;
    const JEdge* el = dl ? &edge_rec(1) : nullptr;
    // the corners: the parts beside the one above, if they continued it
    const JEdge* etl = ea && el && ea->lst && da + 1 <= edg_n && edge_fits(edge_rec(da + 1), false, false) ? &edge_rec(da + 1) : nullptr;
    const JEdge* etr = ea && da >= 2 && edge_rec(da - 1).lst && edge_fits(edge_rec(da - 1), false, false) ? &edge_rec(da - 1) : nullptr;
    for (int c = 0; c < npl; c++) {
      JPlane& p = pl[c];
      if (ea) {
        const JEdgeC& x = ea->c[c];
        p.top = x.bc, p.tnz = x.bnz;
        for (int bx = 0; bx < p.w; bx++) p.side_put(p.ri(bx, -1), x.bs[bx]);
      }
      if (el) p.lft = el->c[c].rc, p.lnz = el->c[c].rnz, p.lside = el->c[c].rs;
      if (etl) {
        const JEdgeC& x = etl->c[c];
        p.tlc = x.bc + ((sz)x.w - 1) * 64, p.tlnz = x.bnz[x.w - 1];
      }
      if (etr) p.trc = etr->c[c].bc, p.trnz = etr->c[c].bnz[0];
    }
  }
  // --- version 8: a part that takes the blocks of a kept one (Motion
  // JPEG's frame before, a burst's photograph before) as context: where
  // the part kept has this one's form (components, sampling, sizes,
  // quantization), ctl(kCtlTmp) 1 if it does, and the motion (the
  // compressor's choices, tmp_pick()). A part of kind kPartJpegKept (keep:
  // compressing, the next image has this one's frame) is kept in its
  // place, at most 2^20 blocks. Returns keep
  template <class JI>
  int tmp_open(const JI& ji) {
    const int keep = ji.keep;
    ji_prec = ji.prec;
    for (int c = 0; c < npl; c++) {
      cur_rw[c] = ((i64)ji.X * ji.hs[c] + ji.maxh - 1) / ji.maxh;
      cur_rh[c] = ((i64)ji.Y * ji.vs[c] + ji.maxv - 1) / ji.maxv;
      const bool one = ji.nc == 1;
      cur_ux[c] = one ? 1 : ji.hs[c], cur_uy[c] = one ? 1 : ji.vs[c];
      cur_cw[c] = q_min(ji.X / (8 * (one ? 1 : ji.maxh)) * cur_ux[c], pl[c].w);
      cur_ch[c] = q_min(ji.Y / (8 * (one ? 1 : ji.maxv)) * cur_uy[c], pl[c].h);
    }
    ks_on = false;
    // (version 58: not of its shape, a rectangle of it, ks_open();
    // version 112: of its shape and smaller, a rectangle of it if
    // ctl(kCtlKss), ks_open(true), else the whole, scaled_open())
    if (kp_mode == 2) {
      if (!kp_shape()) ks_open();
      else {
        if (ks_v112_ && cur_rw[0] < kp_rw[0] && cur_rh[0] < kp_rh[0]) ks_open(true);
        if (!ks_on) scaled_open();
      }
    }
    // (version 56: a gray part after a kept part of more components takes
    // its luma alone, as a gray part kept, kp_luma(); then as below)
    if (kp_mode == 1 && kp_nc > 1 && npl == 1) kp_luma();
    bool can = kp_nc == npl && kp_mode == 1;
    tm_sq = true, tn_on = tn_pk = false, lm_on = lm_pk = false;
    // (version 55: where a transform takes the kept part to this part's
    // sampling and to its size or larger, ctl(kCtlKtr) which, kt_apply();
    // if it is larger, ctl(kCtlKcrop) whether this part is a crop of it,
    // then the crop's place, ctl(kCtlKoX) and ctl(kCtlKoY) in iMCUs,
    // kc_apply(): the compressor's choices, kt_pick())
    if (can) {
      int mask = 0;
      for (int t = 0; t < 8; t++)
        if (kt_fits(t)) mask |= 1 << t;
      if (mask) {
        int t = 0, cr = 0, ox = 0, oy = 0;
        if (ENC) kt_pick(mask, t, cr, ox, oy);
        t = (int)this->ctl(kCtlKtr, t);
        if (t < 0 || t > 7 || !(mask >> t & 1)) err_raise("corrupt stream: a kept part's transform %d", t);
        if (t) kt_apply(t);
        bool same = true;
        for (int c = 0; c < npl; c++) same = same && kp_w[c] == pl[c].w && kp_h[c] == pl[c].h;
        if (!same) {
          cr = (int)this->ctl(kCtlKcrop, cr);
          if (cr < 0 || cr > 1) err_raise("corrupt stream: a part's crop flag %d", cr);
          if (cr) {
            ox = (int)this->ctl(kCtlKoX, ox), oy = (int)this->ctl(kCtlKoY, oy);
            if (ox < 0 || oy < 0 || ox > kc_max(0) || oy > kc_max(1)) err_raise("corrupt stream: a crop at %d %d", ox, oy);
            kc_apply(ox, oy);
          } else if (kp_rw[0] >= cur_rw[0] && kp_rh[0] >= cur_rh[0] && kp_shape()) {
            // (not a crop, but of the kept part's shape: its pixels, as
            // the part a preview takes, version 9's; version 102: reduced
            // as far as this part allows, kp_by(), as a part kept for it
            // is)
            kp_pixels(kp_v102_ ? kp_by() : 0);
            scaled_open();
            can = false;
          } else if (!kp_shape()) {
            // (version 58: nor of its shape: a rectangle of it, ks_open())
            ks_open();
            can = can && kp_mode == 1;
          }
        }
      } else if (kp_shape()) {
        // (version 57: none fits, the kept part smaller or of other
        // sampling, but it is of this part's shape: its pixels, as a part
        // takes a preview's, version 9's)
        kp_pixels();
        scaled_open();
        can = false;
      } else {
        ks_open();
        can = can && kp_mode == 1;
      }
    }
    for (int c = 0; c < npl && can; c++) {
      const JPlane& p = pl[c];
      can = kp_w[c] == p.w && kp_h[c] == p.h && kp_sx[c] == p.sx && kp_sy[c] == p.sy;
      if (memcmp(kp_q[c], p.q, sizeof p.q)) tm_sq = false;
    }
    if (can) {
      int dx = 0, dy = 0;
      int on = ENC ? tmp_pick(dx, dy) : 0;
      on = (int)this->ctl(kCtlTmp, on);
      if (on < 0 || on > 1) err_raise("corrupt stream: a part's context flag %d", on);
      if (on) {
        tcon_ = true;
        // the motion: the kept part's pixels at (x + dx, y + dy) predict
        // this part's at (x, y), dx and dy in quarter luma pixels (2v, or
        // -2v - 1 if negative); (0, 0) the kept blocks themselves
        i64 zx = this->ctl(kCtlMvX, dx >= 0 ? 2 * (i64)dx : -2 * (i64)dx - 1);
        i64 zy = this->ctl(kCtlMvY, dy >= 0 ? 2 * (i64)dy : -2 * (i64)dy - 1);
        if (zx < 0 || zx > 8191 || zy < 0 || zy > 8191) err_raise("corrupt stream: a part's motion %lld %lld", (long long)zx, (long long)zy);
        dx = zx & 1 ? -(int)(zx >> 1) - 1 : (int)(zx >> 1), dy = zy & 1 ? -(int)(zy >> 1) - 1 : (int)(zy >> 1);
        // version 49: whether the kept part's pixels go through a tone
        // curve, and its knots' offsets, each component's (the first, then
        // each from the one before: 2v, or -2v - 1 if negative)
        const i64 t = this->ctl(kCtlTone, ENC && tn_pk);
        if (t < 0 || t > 1) err_raise("corrupt stream: a part's tone flag %lld", (long long)t);
        tn_on = t;
        if (tn_on && ji.prec < 8) err_raise("corrupt stream: a tone curve at %d bits", ji.prec);
        if (tn_on) tn_init(ji.prec), tn_code(npl);
        // version 50: whether the kept part moves tile by tile, and each
        // tile's motion, in rows: whether it is the one predicted
        // (lm_pred()), and if not, its differences from it (lm_bit())
        const i64 lt = this->ctl(kCtlLmv, ENC && lm_pk);
        if (lt < 0 || lt > 1) err_raise("corrupt stream: a part's motion field flag %lld", (long long)lt);
        lm_on = lt;
        if (lm_on) {
          // (the tiles' size, 8 << z)
          const i64 z = this->ctl(kCtlLmvT, ENC ? 31 - __builtin_clz((u32)lm_t) - 3 : 0);
          if (z < 0 || z > 3) err_raise("corrupt stream: a part's tiles of size %lld", (long long)z);
          lm_t = 8 << z;
          lm_dim();
          if (!lm_v) lm_v = (i16*)mem_alloc((sz)lm_nx * lm_ny * 2 * sizeof(i16));
          u8* sf = (u8*)mem_alloc((sz)lm_nx * lm_ny);
          for (int ty = 0; ty < lm_ny; ty++)
            for (int tx = 0; tx < lm_nx; tx++) {
              int px, py, sp[2];
              lm_pred(tx, ty, dx, dy, px, py, sp);
              const int pv[2] = {px, py};
              i16* v = lm_v + 2 * ((sz)ty * lm_nx + tx);
              // (whether the one predicted: in context of the
              // neighbours' spread and the left's and the above's flags)
              const int s2 = sp[0] + sp[1], sl = tx ? sf[(sz)ty * lm_nx + tx - 1] : 1, sa = ty ? sf[(sz)(ty - 1) * lm_nx + tx] : 1;
              const int s = lm_bit((s2 ? s2 < 8 ? 1 : 2 : 0) * 4 + sl * 2 + sa, ENC && v[0] == px && v[1] == py);
              sf[(sz)ty * lm_nx + tx] = (u8)s;
              if (s) {
                v[0] = (i16)px, v[1] = (i16)py;
                continue;
              }
              // (else each difference: whether 0 (not y's if x's is), in
              // context of its spread; its sign; its size's bits, 2^e <=
              // |d| < 2^(e+1): e in unary, then the bits below its top)
              i64 e[2];
              for (int k = 0; k < 2; k++) {
                const i64 d = ENC ? (i64)v[k] - pv[k] : 0;
                const int cl = sp[k] ? sp[k] < 4 ? 1 : sp[k] < 16 ? 2 : 3 : 0;
                e[k] = pv[k];
                if (!(k && e[0] == px) && lm_bit(12 + k * 4 + cl, ENC && !d)) continue;
                const int ng = lm_bit(20 + k, ENC && d < 0);
                const i64 a = d < 0 ? -d : d;
                const int E = ENC ? 63 - __builtin_clzll((u64)a) : 0;
                int n = 0;
                while (n < 12 && lm_bit(22 + (k * 4 + cl) * 12 + q_min(n, 11), ENC && n < E)) n++;
                if (n >= 12) err_raise("corrupt stream: a tile's motion");
                i64 r = 1;
                for (int j = n - 1; j >= 0; j--) r = 2 * r + lm_bit(j == n - 1 ? 118 + k * 16 + n : 150 + k, ENC && (a >> j & 1));
                e[k] = pv[k] + (ng ? -r : r);
                if (e[k] < -2047 || e[k] > 2047) err_raise("corrupt stream: a tile's motion");
              }
              v[0] = (i16)e[0], v[1] = (i16)e[1];
            }
          mem_free(sf);
        }
        if (!tm_on) tm_init();
        mv_dx = dx, mv_dy = dy;
        for (int c = 0; c < npl; c++) {
          JPlane& p = pl[c];
          if (!dx && !dy && tm_sq && !tn_on && !lm_on) {
            p.prev = kp[c];
            continue;
          }
          // (the block rows kept: 4; moved tile by tile, as many as a row
          // of blocks takes from, its tiles' motions' rows apart, at most
          // the plane's)
          int n = 4;
          if (lm_on) {
            int lo = 0, hi = 0;
            const int uy = 4 * p.sy;
            for (sz i = 0; i < (sz)lm_nx * lm_ny; i++) {
              const int v = lm_v[2 * i + 1], oy = v >= 0 ? v / uy : -((-v + uy - 1) / uy);
              if (!i || oy < lo) lo = oy;
              if (!i || oy > hi) hi = oy;
            }
            n = q_min((hi - lo + 10) / 8 + 2, p.h);
          }
          mvn[c] = n;
          mvpx[c] = (i16*)mem_alloc((sz)p.w * 8 * 8 * n * sizeof(i16));
          mvtag[c] = (int*)mem_alloc((sz)n * sizeof(int));
          mvrow[c] = (short*)mem_alloc((sz)p.w * 64 * sizeof(short));
          for (int k = 0; k < n; k++) mvtag[c][k] = -1;
          p.prev = mvrow[c], p.prow = true;
        }
      }
    }
    if (keep == 1 && j_blocks(npl, pl) > ((u64)1 << 20)) err_raise("corrupt stream: a part of more than 2^20 blocks kept");
    if (keep == 2) {
      // version 9: the reduction the part is kept with
      keep_s = (int)this->ctl(kCtlKeepS, ENC ? ji.ks : 0);
      if (keep_s < 0 || keep_s > 3 || (j_blocks(npl, pl) * 64 >> (2 * keep_s)) > ((u64)1 << 26))
        err_raise("corrupt stream: a part kept reduced %d times", keep_s);
    }
    return keep;
  }
  // version 9: a part that takes a kept one of its shape, larger or smaller
  // (a camera's photograph before its preview, a preview before the
  // photograph) as context, its pixels resampled to this part's size:
  // where the kept part has as many components (or either is gray: the
  // luma alone), ctl(kCtlTmp) 1 if it does (the compressor's choice: if
  // the luma DCs' differences from the prediction are below 0.7 of those
  // from the left neighbours, on average), then ctl(kCtlKern) the kernel
  // it is resampled with (JScaler; the compressor's: the one whose luma
  // prediction differs from this part's by the fewest bits, over every 4th
  // row of blocks, of 64 rows or more; the context's test over those too).
  // Version 64: then ctl(kCtlTone) whether its pixels go through a tone
  // curve, and its knots (tn_code(), each of its components': the
  // compressor's, the curve tn_fit() fits to every 4th row of blocks, if
  // the luma's takes the pixels 1/10 nearer and the context's test passes
  // with it, in a part of 256 luma blocks or more)
  void scaled_open() {
    const int nk = kp_nc < npl ? kp_nc : npl;
    bool can = kp_nc == npl || nk == 1;
    for (int c = 0; c < nk && can; c++) can = cur_rw[c] > 0 && cur_rh[c] > 0;
    if (!can) return;
    auto open = [&](int c, int kern) {
      const JPlane& p = pl[c];
      i64 rc[4];
      if (ks_on) ks_plane(c, rc);
      scl[c].open((const i16*)kp[c], kp_pw[c], kp_ph[c], kp_s, kp_rw[c], kp_rh[c], cur_rw[c], cur_rh[c], p.w, p.h, p.q, kern, ks_on ? rc : nullptr);
    };
    int on = 0, kern = 0;
    bool stn = false;
    // (compressing, version 64: the curve that takes the kept part's pixels
    // resampled with kernel kern to this part's, over every bs-th row of
    // blocks, each component's; whether the luma's takes them 1/10 nearer)
    auto tone_fit = [&](int kern, int bs) {
      tn_init(ji_prec);
      for (int c = 0; c < nk; c++) {
        const JPlane& p = pl[c];
        const int b = c ? (p.h >= 64 ? 4 : 1) : bs, nr = (p.h + b - 1) / b;
        const sz W = (sz)p.w * 8;
        i16* pc = (i16*)mem_alloc(W * 8 * nr * 2 * sizeof(i16));
        i16* pk = pc + W * 8 * nr;
        open(c, kern);
        for (int by = 0, i = 0; by < p.h; by += b, i++) {
          j_row_pixels(p.coef + (sz)by * p.w * 64, p.q, p.w, pc + (sz)i * 8 * W);
          i16* o = pk + (sz)i * 8 * W;
          scl[c].pixels(by, [&](int bx, const i32* px) {
            for (int k = 0; k < 64; k++) o[(sz)(k >> 3) * W + (sz)bx * 8 + (k & 7)] = (i16)q_clamp<i32>(px[k], -32768, 32767);
          });
        }
        scl[c].Quit();
        auto live = [&](int x, int y) {
          const int bx = x >> 3, by = (y >> 3) * b;
          return (!p.cut_on || !p.cut_dc || p.cut_mcu(bx, by) < p.cut_k) && !p.gap_dead(bx, by);
        };
        const bool t = tn_fit_px(live, pc, pk, (int)W, 8 * nr, 0, 0, c, nullptr);
        mem_free(pc);
        if (!c && !t) return false;
      }
      return true;
    };
    if (ENC) {
      const JPlane& p = pl[0];
      const sz rn = (sz)p.w * 64;
      short* r = (short*)mem_alloc(rn * sizeof(short));
      const int bs = p.h >= 64 ? 4 : 1;
      // (the DCs of those rows: of the kernel the least so far in dc[0])
      short* dcb = (short*)mem_alloc((sz)p.w * p.h * 2 * sizeof(short));
      short* dc[2] = {dcb, dcb + (sz)p.w * p.h};
      i64 best = -1;
      for (int k = 0; k < 4; k++) {
        open(0, k);
        i64 l = 0;
        for (int by = 0; by < p.h; by += bs) {
          scl[0].row(by, r);
          const short* f = p.coef + (sz)by * rn;
          for (sz i = 0; i < rn; i++) {
            const u32 d = q_abs((i32)f[i] - r[i]);
            l += d ? 32 - __builtin_clz(d) : 0;
          }
          for (int bx = 0; bx < p.w; bx++) dc[1][(sz)by * p.w + bx] = r[(sz)bx * 64];
        }
        scl[0].Quit();
        if (best < 0 || l < best) {
          short* t = dc[0];
          best = l, kern = k, dc[0] = dc[1], dc[1] = t;
        }
      }
      i64 cv[4];  // (version 59: of the blocks a rectangle around the kept part covers)
      if (ks_on) ks_cover(ks_r, cv);
      on = tmp_dc_pick(dc[0], bs, ks_on ? cv : nullptr);
      // (version 64: in a part of 256 luma blocks at least (a smaller one's
      // curve takes more bits than it saves), the DCs through the curve,
      // its context's test)
      if (ji_prec >= 8 && (i64)p.w * p.h >= 256 && tone_fit(kern, bs)) {
        open(0, kern);
        scl[0].tone(tn_y[0], tn_lo, tn_sh);
        for (int by = 0; by < p.h; by += bs) {
          scl[0].row(by, r);
          for (int bx = 0; bx < p.w; bx++) dc[1][(sz)by * p.w + bx] = r[(sz)bx * 64];
        }
        scl[0].Quit();
        if (tmp_dc_pick(dc[1], bs, ks_on ? cv : nullptr)) on = 1, stn = true;
      }
      mem_free(dcb), mem_free(r);
    }
    on = (int)this->ctl(kCtlTmp, on);
    if (on < 0 || on > 1) err_raise("corrupt stream: a part's context flag %d", on);
    if (!on) return;
    kern = (int)this->ctl(kCtlKern, kern);
    if (kern < 0 || kern > 3) err_raise("corrupt stream: a part's kernel %d", kern);
    bool tone = false;
    if (ji_prec >= 8) {
      const i64 t = this->ctl(kCtlTone, ENC && stn);
      if (t < 0 || t > 1) err_raise("corrupt stream: a part's tone flag %lld", (long long)t);
      tone = t;
      if (tone) tn_init(ji_prec), tn_code(nk);
    }
    if (!tm_on) tm_init();
    for (int c = 0; c < nk; c++) {
      open(c, kern);
      if (tone) scl[c].tone(tn_y[c], tn_lo, tn_sh);
      mvrow[c] = (short*)mem_alloc((sz)pl[c].w * 64 * sizeof(short));
      pl[c].prev = mvrow[c], pl[c].prow = true;
    }
    sc_on = true;
  }
  // compressing: whether the luma DCs predicted (dc, one a block, of every
  // bs-th row of blocks) are nearer this part's than its blocks' DCs are to
  // their left neighbours' (below 0.7 of that, on average), of 16 luma
  // blocks at least (before a cut; of those cv covers, if given:
  // ks_cover())
  int tmp_dc_pick(const short* dc, int bs, const i64* cv = nullptr) const {
    const JPlane& p = pl[0];
    auto live = [&](int bx, int by) {
      if (cv && (bx < cv[0] || bx >= cv[1] || by < cv[2] || by >= cv[3])) return false;
      return !p.cut_on || !p.cut_dc || p.cut_mcu(bx, by) < p.cut_k;
    };
    i64 st = 0, ss = 0, nt = 0, ns = 0;
    for (int by = 0; by < p.h; by += bs)
      for (int bx = 0; bx < p.w; bx++) {
        if (!live(bx, by)) continue;
        const sz i = ((sz)by * p.w + bx) * 64;
        st += q_abs64((i64)p.coef[i] - dc[(sz)by * p.w + bx]), nt++;
        if (bx && live(bx - 1, by)) ss += q_abs64((i64)p.coef[i] - p.coef[i - 64]), ns++;
      }
    if (nt < 16) return 0;
    return 10 * st * ns < 7 * ss * nt || !st;
  }
  // the sum of n DCs' (d[2 i]) differences from those of the kept part
  // (d[2 i + 1]) fitted to them, g v + o (least squares, g 1/2 to 2): an
  // exposure change between the two
  static i64 tmp_dev(const i32* d, i64 n, i64* gp = nullptr) {
    i64 sc = 0, sv = 0;
    for (i64 i = 0; i < n; i++) sc += d[2 * i], sv += d[2 * i + 1];
    const i64 mc = sc / n, mv = sv / n;
    i64 sxx = 0, sxy = 0;
    for (i64 i = 0; i < n; i++) {
      const i64 a = d[2 * i + 1] - mv;
      sxx += a * a, sxy += a * (d[2 * i] - mc);
    }
    while (sxx > ((i64)1 << 40) || q_abs64(sxy) > ((u64)1 << 40)) sxx >>= 1, sxy >>= 1;
    const i64 g = sxx ? q_clamp<i64>(sxy * 256 / sxx, 128, 512) : 256;
    if (gp) *gp = g;
    i64 s = 0;
    for (i64 i = 0; i < n; i++) s += q_abs64(d[2 * i] - mc - ((d[2 * i + 1] - mv) * g >> 8));
    return s;
  }
  // compressing: whether the kept part's luma DCs are nearer this part's
  // than its blocks' DCs are to their left neighbours' (less than 0.7 of
  // that, on average; the nearer of the DCs as they are and fitted,
  // tmp_dev()), or its AC coefficients' differences from this part's take
  // fewer bits than this part's (below 0.95 of them: their sizes'), in a
  // part of 256 luma blocks at least (the fits that take the kept blocks
  // start untrained; a cut part's blocks before the cut only). The kept
  // part is taken moved (dx, dy), by the motion its pixels best match
  // this part's by (j_motion()), if its moved blocks' coefficients differ
  // from this part's by 1/8 fewer bits (their sizes'), else as it is.
  // Version 49: a kept part of other quantization is taken through its
  // pixels, requantized (tm_sq false), and its pixels can go through a tone
  // curve (tn_pk, tn_o)
  // compressing, version 50: each tile's motion (lm_v), by which pixels old
  // (W x H, the luma's, x8) best match cur: in rows, the least sum of the
  // absolute differences over the tile (old's between pixels bilinear,
  // past its edges the edges') and a penalty for a motion not the one
  // predicted; of (gx, gy) (the motion taken), (mx, my) (found), none, the
  // one predicted and the neighbours', then within 24 pixels of the best
  // of them in 4x4 means, then within 2 pixels, a half and a quarter
  void lm_search(const i16* cur, const i16* old, int W, int H, int gx, int gy, int mx, int my, bool cp) {
    const JPlane& P = pl[0];
    short* mb = (short*)mem_alloc((sz)P.w * 64 * sizeof(short));
    const int w4 = W / 4, h4 = H / 4;
    i32* a = (i32*)mem_alloc((sz)w4 * h4 * 2 * sizeof(i32));
    i32* b = a + (sz)w4 * h4;
    for (int y = 0; y < h4; y++)
      for (int x = 0; x < w4; x++) {
        i32 s = 0, t = 0;
        for (int k = 0; k < 16; k++) {
          const sz i = (sz)(4 * y + k / 4) * W + 4 * x + k % 4;
          s += cur[i], t += old[i];
        }
        a[(sz)y * w4 + x] = s, b[(sz)y * w4 + x] = t;
      }
    const i64 lam = (i64)16 * lm_t * lm_t, lam2 = (i64)8 * lm_t * lm_t;
    for (int ty = 0; ty < lm_ny; ty++)
      for (int tx = 0; tx < lm_nx; tx++) {
        const int x0 = tx * lm_t, y0 = ty * lm_t, x1 = q_min(W, x0 + lm_t), y1 = q_min(H, y0 + lm_t);
        int px, py;
        lm_pred(tx, ty, gx, gy, px, py);
        // (the sum at (vx, vy) quarter pixels, times 16; past lim, lim; a
        // row's in 32 bits: at most 64 pixels' differences under 2^20)
        auto sad = [&](int vx, int vy, i64 lim) -> i64 {
          const int ix = vx >> 2, fx = vx & 3, iy = vy >> 2, fy = vy & 3;
          const i32 w00 = (4 - fx) * (4 - fy), w01 = fx * (4 - fy), w10 = (4 - fx) * fy, w11 = fx * fy;
          i64 s = 0;
          const bool in = x0 + ix >= 0 && x1 + ix + 1 < W && y0 + iy >= 0 && y1 + iy + 1 < H;
          // (past old's edges the edges': its rows and columns clamped,
          // copied to ub and db)
          i16 ub[72], db[72];
          for (int y = y0; y < y1 && s < lim; y++) {
            const i16* r = cur + (sz)y * W + x0;
            if (in) {
              const i16* u = old + (sz)(y + iy) * W + ix + x0;
              s += j_row_sad(r, u, u + W, x1 - x0, w00, w01, w10, w11);
              continue;
            }
            // (of its n + 1, kl before old's first column, from kr past
            // its last)
            const i16 *u = old + (sz)q_clamp(y + iy, 0, H - 1) * W, *d = old + (sz)q_clamp(y + iy + 1, 0, H - 1) * W;
            const int n = x1 - x0, kl = q_clamp(-(x0 + ix), 0, n + 1), kr = q_clamp(W - (x0 + ix), kl, n + 1);
            for (int k = 0; k < kl; k++) ub[k] = u[0], db[k] = d[0];
            if (kr > kl) memcpy(ub + kl, u + x0 + ix + kl, (sz)(kr - kl) * sizeof *ub), memcpy(db + kl, d + x0 + ix + kl, (sz)(kr - kl) * sizeof *db);
            for (int k = kr; k <= n; k++) ub[k] = u[W - 1], db[k] = d[W - 1];
            s += j_row_sad(r, ub, db, n, w00, w01, w10, w11);
          }
          return s;
        };
        i64 best = -1;
        int bx = 0, by = 0;
        // (a tile's vector within 2047, and within 4095 of the one
        // predicted: the first tile's is the global motion, up to 4096)
        auto fits = [&](int vx, int vy) { return q_abs(vx) <= 2047 && q_abs(vy) <= 2047 && q_abs(vx - px) <= 4095 && q_abs(vy - py) <= 4095; };
        // (a vector tried before not again: its sum is the same)
        int tv[64][2], ntv = 0;
        auto try_ = [&](int vx, int vy) {
          if (!fits(vx, vy)) return;
          for (int i = 0; i < ntv; i++)
            if (tv[i][0] == vx && tv[i][1] == vy) return;
          if (ntv < 64) tv[ntv][0] = vx, tv[ntv][1] = vy, ntv++;
          const i64 pen = vx == px && vy == py ? 0 : lam + lam2 * (tn_bits(vx - px) + tn_bits(vy - py));
          if (best >= 0 && pen >= best) return;
          const i64 c = sad(vx, vy, best < 0 ? ((i64)1 << 62) : best - pen) + pen;
          if (best < 0 || c < best) best = c, bx = vx, by = vy;
        };
        try_(px, py), try_(gx, gy), try_(mx, my), try_(0, 0);
        if (!fits(px, py)) try_(q_clamp(px, -2047, 2047), q_clamp(py, -2047, 2047));
        if (tx) try_(lm_v[2 * ((sz)ty * lm_nx + tx - 1)], lm_v[2 * ((sz)ty * lm_nx + tx - 1) + 1]);
        if (ty) try_(lm_v[2 * ((sz)(ty - 1) * lm_nx + tx)], lm_v[2 * ((sz)(ty - 1) * lm_nx + tx) + 1]);
        if (ty && tx + 1 < lm_nx) try_(lm_v[2 * ((sz)(ty - 1) * lm_nx + tx + 1)], lm_v[2 * ((sz)(ty - 1) * lm_nx + tx + 1) + 1]);
        // (the means: within 6 of the best's)
        {
          const int cx = (bx >= 0 ? bx + 8 : bx - 8) / 16, cy = (by >= 0 ? by + 8 : by - 8) / 16;
          const int u0 = x0 / 4, u1 = (x1 + 3) / 4, v0 = y0 / 4, v1 = (y1 + 3) / 4;
          // (the tile's means and the kept ones within 6 of it at (cx,
          // cy), past the edges the edges', copied once: at most 16 x 16
          // and 28 x 28)
          const int nu = u1 - u0, nv = v1 - v0, kw = nu + 12;
          i32 rt[16 * 16], kt[28 * 28 + 8];  // (8 past the last row, read in lanes not taken)
          for (int y = 0; y < nv; y++)
            for (int x = 0; x < nu; x++) rt[y * nu + x] = a[(sz)q_min(v0 + y, h4 - 1) * w4 + q_min(u0 + x, w4 - 1)];
          for (int y = 0; y < nv + 12; y++)
            for (int x = 0; x < kw; x++) kt[y * kw + x] = b[(sz)q_clamp(v0 + y + cy - 6, 0, h4 - 1) * w4 + q_clamp(u0 + x + cx - 6, 0, w4 - 1)];
          i64 ms = -1;
          int qx = cx, qy = cy;
#ifdef PJPG_AVX2
          // (a row of 13 offsets at a time, in lanes, every sum whole: one
          // past ms, stopped or not, is not taken; a lane's under 2^28)
          for (int x = 0; x < 8; x++) kt[(nv + 12) * kw + x] = 0;
          for (int oy = cy - 6; oy <= cy + 6; oy++) {
            __m256i s0 = _mm256_setzero_si256(), s1 = s0;
            for (int y = 0; y < nv; y++) {
              const i32 *r = rt + y * nu, *u = kt + (y + oy - cy + 6) * kw;
              for (int x = 0; x < nu; x++) {
                const __m256i b = _mm256_set1_epi32(r[x]);
                s0 = _mm256_add_epi32(s0, _mm256_abs_epi32(_mm256_sub_epi32(b, _mm256_loadu_si256((const __m256i*)(u + x)))));
                s1 = _mm256_add_epi32(s1, _mm256_abs_epi32(_mm256_sub_epi32(b, _mm256_loadu_si256((const __m256i*)(u + x + 8)))));
              }
            }
            alignas(32) i32 sv[16];
            _mm256_store_si256((__m256i*)sv, s0), _mm256_store_si256((__m256i*)(sv + 8), s1);
            for (int j = 0; j < 13; j++)
              if (ms < 0 || sv[j] < ms) ms = sv[j], qx = cx - 6 + j, qy = oy;
          }
#else
          for (int oy = cy - 6; oy <= cy + 6; oy++)
            for (int ox = cx - 6; ox <= cx + 6; ox++) {
              i64 s = 0;
              for (int y = 0; y < nv && (ms < 0 || s < ms); y++) {
                const i32 *r = rt + y * nu, *u = kt + (y + oy - cy + 6) * kw + ox - cx + 6;
                for (int x = 0; x < nu; x++) s += q_abs(r[x] - u[x]);
              }
              if (ms < 0 || s < ms) ms = s, qx = ox, qy = oy;
            }
#endif
          try_(16 * qx, 16 * qy);
        }
        for (int st = 8; st >= 1; st /= 2) {
          const int cx = bx, cy = by;
          for (int oy = -1; oy <= 1; oy++)
            for (int ox = -1; ox <= 1; ox++)
              if (ox || oy) try_(cx + st * ox, cy + st * oy);
        }
        // (then of that, the one predicted and that's 8 neighbours a quarter
        // pixel away, the least sum of the sizes of its blocks' differences
        // from the tile's: what the model sees)
        {
          const int b0 = x0 / 8, b1 = (x1 + 7) / 8;
          auto cost = [&](int vx, int vy, i64 lim) -> i64 {
            i64 c = 0;
            for (int yb = y0 / 8; yb < (y1 + 7) / 8 && c < lim; yb++) {
              const short* v = mb + (sz)b0 * 64;
              if (!vx && !vy && cp) v = kp[0] + ((sz)yb * P.w + b0) * 64;
              else j_moved_row([&](int y) { return old + (sz)y * W; }, P.w, P.h, 1, 1, vx, vy, P, yb, mb, b0, b1);
              const short* k = P.coef + ((sz)yb * P.w + b0) * 64;
              // (the sizes of differences under 2^16 by four steps of a
              // binary search, without a branch: in vector lanes)
              i32 cr = 0;
              for (int i = 0; i < (b1 - b0) * 64; i++) {
                u32 a = (u32)q_abs((i32)k[i] - v[i]), t;
                t = (u32)(a > 255) << 3, cr += (i32)t, a >>= t;
                t = (u32)(a > 15) << 2, cr += (i32)t, a >>= t;
                t = (u32)(a > 3) << 1, cr += (i32)t, a >>= t;
                t = (u32)(a > 1), cr += (i32)t, a >>= t;
                cr += (i32)a;
              }
              c += cr;
            }
            return c;
          };
          i64 bc = cost(bx, by, (i64)1 << 62);
          const int cx = bx, cy = by;
          int cv[9][2], nc = 0;
          auto add = [&](int vx, int vy) {
            for (int i = 0; i < nc; i++)
              if (cv[i][0] == vx && cv[i][1] == vy) return;
            if (fits(vx, vy)) cv[nc][0] = vx, cv[nc][1] = vy, nc++;
          };
          if (px != cx || py != cy) add(px, py);
          for (int oy = -1; oy <= 1; oy++)
            for (int ox = -1; ox <= 1; ox++)
              if (ox || oy) add(cx + ox, cy + oy);
          // (a candidate's sum stopped once past the best's)
          for (int i = 0; i < nc; i++) {
            const i64 c = cost(cv[i][0], cv[i][1], bc);
            if (c < bc) bc = c, bx = cv[i][0], by = cv[i][1];
          }
        }
        lm_v[2 * ((sz)ty * lm_nx + tx)] = (i16)bx, lm_v[2 * ((sz)ty * lm_nx + tx) + 1] = (i16)by;
      }
    mem_free(a), mem_free(mb);
  }
  // compressing: a flag a block of w x h (of pixels px, as j_row_pixels()
  // gives them) whose pixels go past the range by more than half it, null
  // if none does
  u8* tp_bad(const i16* px, int w, int h) const {
    const i32 lo = -(1 << (ji_prec + 2)) - (1 << (ji_prec + 1)), hi = (1 << (ji_prec + 2)) + (1 << (ji_prec + 1)) - 1;
    const sz W = (sz)w * 8;
    u8* f = nullptr;
    for (int by = 0; by < h; by++)
      for (int bx = 0; bx < w; bx++) {
        bool g = false;
        for (int y = 0; y < 8 && !g; y++)
          for (int x = 0; x < 8; x++) {
            const i32 v = px[((sz)by * 8 + y) * W + (sz)bx * 8 + x];
            g |= v < lo || v > hi;
          }
        if (!g) continue;
        if (!f) f = (u8*)mem_alloc((sz)w * h), memset(f, 0, (sz)w * h);
        f[(sz)by * w + bx] = 1;
      }
    return f;
  }
  // compressing: whether the kept part is far from this one's picture,
  // so that tmp_pick() searches no motion, tone curve or tile field for
  // it (compressor only: it takes no context then): under 1/64 of the
  // luma blocks (live: before a cut, not garbage) within 2 levels of the
  // kept ones' pixels on average (drawn images changed in part take the
  // context for those, of other quantization too, with little else in
  // common), and the ranks of the means of their pixels in cells of 16x16
  // (or larger, to at most 4096 cells; of 8x8 cells or more) correlated
  // under 5/8, either sign, at every motion of whole cells within 256
  // pixels (overlapping by half or more each way; cells of blocks not
  // live, or of garbage in the kept part (bk), left out; a flat image's
  // not judged): ranks, as a tone curve keeps them, rising or falling,
  // clipped or not. Of the test sets' parts that take the context and are
  // judged, the least 0.80 (an exposure eight times, a damaged kept part,
  // a motion of 37 pixels); unrelated photographs 0.26 to 0.49
  template <class L>
  bool tmp_far(const i16* pc, const i16* pk, sz W, sz H, const u8* bk, L live) const {
    const JPlane& p = pl[0];
    i64 nl = 0, ne = 0;
    for (int by = 0; by < p.h; by++)
      for (int bx = 0; bx < p.w; bx++) {
        if (!live(bx, by)) continue;
        i32 d = 0;
        for (int y = 0; y < 8; y++) {
          const sz i = ((sz)by * 8 + y) * W + (sz)bx * 8;
          for (int x = 0; x < 8; x++) d += q_abs((i32)pc[i + x] - pk[i + x]);
        }
        nl++, ne += d <= 64 * 16;
      }
    if (64 * ne >= nl) return false;
    sz c = 16;
    while ((W / c) * (H / c) > 4096) c *= 2;
    const int cw = (int)(W / c), ch = (int)(H / c), nb = (int)(c / 8);
    if (cw < 8 || ch < 8) return false;
    i32* m = (i32*)mem_alloc((sz)cw * ch * 2 * sizeof(i32));
    i32* n = m + (sz)cw * ch;
    u8* ok = (u8*)mem_alloc((sz)cw * ch);
    for (int y = 0; y < ch; y++)
      for (int x = 0; x < cw; x++) {
        bool g = true;
        for (int j = 0; j < nb * nb && g; j++) {
          const int bx = x * nb + j % nb, by = y * nb + j / nb;
          g = live(bx, by) && (!bk || !bk[(sz)by * p.w + bx]);
        }
        i64 s = 0, t = 0;
        for (sz j = 0; j < c && g; j++) {
          const i16 *u = pc + ((sz)y * c + j) * W + (sz)x * c, *v = pk + ((sz)y * c + j) * W + (sz)x * c;
          for (sz k = 0; k < c; k++) s += u[k], t += v[k];
        }
        ok[(sz)y * cw + x] = g, m[(sz)y * cw + x] = g ? (i32)(s / (i64)(c * c)) : 0, n[(sz)y * cw + x] = g ? (i32)(t / (i64)(c * c)) : 0;
      }
    // (each image's means by their ranks among its cells', twice, ties
    // the mean of theirs: a tone curve, rising or falling, clipped or not,
    // keeps them)
    u64* o = (u64*)mem_alloc((sz)cw * ch * sizeof(u64));
    i32* const mn[2] = {m, n};
    for (i32* v : mn) {
      sz k = 0;
      for (sz i = 0; i < (sz)cw * ch; i++)
        if (ok[i]) o[k++] = (u64)(u32)(v[i] + (1 << 30)) << 32 | i;
      j_sort64(o, k);
      for (sz i = 0, j; i < k; i = j) {
        for (j = i + 1; j < k && o[j] >> 32 == o[i] >> 32;) j++;
        for (sz l = i; l < j; l++) v[(u32)o[l]] = (i32)(i + j - 1);
      }
    }
    mem_free(o);
    // (as 32-bit lanes for the sums below: a cell's mask, 1 where ok, and
    // its ranks' squares, under 2^26; its ranks are 0 where not ok)
    i32* wq = (i32*)mem_alloc((sz)cw * ch * 3 * sizeof(i32));
    i32 *mq = wq + (sz)cw * ch, *nq = mq + (sz)cw * ch;
    bool all = true;
    for (sz i = 0; i < (sz)cw * ch; i++) wq[i] = ok[i], mq[i] = m[i] * m[i], nq[i] = n[i] * n[i], all &= ok[i] != 0;
    // (where every cell is ok, the sums of the ranks and their squares
    // over a rectangle from those over the rectangles from the corner, ig:
    // (cw + 1) x (ch + 1) each, for m, n, mq and nq)
    const sz gw = (sz)cw + 1, gn = gw * ((sz)ch + 1);
    i64* ig = all ? (i64*)mem_alloc(gn * 4 * sizeof(i64)) : nullptr;
    if (all) {
      const i32* const src[4] = {m, n, mq, nq};
      for (int t = 0; t < 4; t++) {
        i64* g = ig + gn * t;
        for (sz x = 0; x < gw; x++) g[x] = 0;
        for (int y = 0; y < ch; y++) {
          i64 r = 0;
          g[(sz)(y + 1) * gw] = 0;
          for (int x = 0; x < cw; x++) r += src[t][(sz)y * cw + x], g[(sz)(y + 1) * gw + x + 1] = g[(sz)y * gw + x + 1] + r;
        }
      }
    }
    auto rect = [&](int t, int xa, int xb, int ya, int yb) {
      const i64* g = ig + gn * t;
      return g[(sz)yb * gw + xb] - g[(sz)ya * gw + xb] - g[(sz)yb * gw + xa] + g[(sz)ya * gw + xa];
    };
    // (the motions in rings about none: a part that takes the context
    // passes at the first few)
    const int R = (int)((256 + c - 1) / c);
    bool apart = true, judged = false;
    for (int r = 0; r <= R && apart; r++)
      for (int vy = -r; vy <= r && apart; vy++)
        for (int vx = -r; vx <= r && apart; vx += (vy == -r || vy == r) ? 1 : 2 * r) {
          if (2 * q_abs(vx) > cw || 2 * q_abs(vy) > ch) continue;
          const int x0 = vx < 0 ? -vx : 0, x1 = vx > 0 ? cw - vx : cw, y0 = vy < 0 ? -vy : 0, y1 = vy > 0 ? ch - vy : ch;
          // (the cells ok in both, by their masks: k, sa and sb under 2^31,
          // the others summed 16 cells at a time in 32 bits; where all are,
          // all but sab from ig)
          i64 k = 0, sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
          if (all) {
            k = (i64)(x1 - x0) * (y1 - y0);
            sa = rect(0, x0, x1, y0, y1), sb = rect(1, x0 + vx, x1 + vx, y0 + vy, y1 + vy);
            saa = rect(2, x0, x1, y0, y1), sbb = rect(3, x0 + vx, x1 + vx, y0 + vy, y1 + vy);
            for (int y = y0; y < y1; y++) {
              const i32 *ra = m + (sz)y * cw, *rb = n + (sz)(y + vy) * cw + vx;
              for (int x = x0; x < x1; x += 16) {
                const int xe = q_min(x + 16, x1);
                i32 tab = 0;
                for (int u = x; u < xe; u++) tab += ra[u] * rb[u];
                sab += tab;
              }
            }
          } else {
            i32 k3 = 0, sa3 = 0, sb3 = 0;
            for (int y = y0; y < y1; y++) {
              const sz i = (sz)y * cw, j = (sz)(y + vy) * cw + vx;
              const i32 *wa = wq + i, *ra = m + i, *qa = mq + i, *wb = wq + j, *rb = n + j, *qb = nq + j;
              for (int x = x0; x < x1; x += 16) {
                const int xe = q_min(x + 16, x1);
                i32 ta = 0, tb = 0, tab = 0;
                for (int u = x; u < xe; u++) {
                  k3 += wa[u] * wb[u], sa3 += ra[u] * wb[u], sb3 += rb[u] * wa[u];
                  ta += qa[u] * wb[u], tb += qb[u] * wa[u], tab += ra[u] * rb[u];
                }
                saa += ta, sbb += tb, sab += tab;
              }
            }
            k = k3, sa = sa3, sb = sb3;
          }
          if (k < 32) continue;
          i64 va = k * saa - sa * sa, vb = k * sbb - sb * sb, cv = k * sab - sa * sb;
          if (va <= 0 || vb <= 0) {
            apart = false;  // (flat: not judged)
            break;
          }
          judged = true;
          cv = q_abs64(cv);
          while (va >= ((i64)1 << 28) || vb >= ((i64)1 << 28) || cv >= ((i64)1 << 28)) va >>= 1, vb >>= 1, cv >>= 1;
          // (|cv| / sqrt(va vb) >= 5/8)
          if ((u64)64 * (u64)(cv * cv) >= (u64)25 * (u64)(va * vb)) apart = false;
        }
    mem_free(m), mem_free(ok), mem_free(wq), mem_free(ig);
    return apart && judged;
  }
  int tmp_pick(int& dx, int& dy) {
    const JPlane& p = pl[0];
    dx = dy = 0;
    // (the context for a part of 64 blocks or more: 256 before, though a
    // copy of an image of 216 takes 4/5 its bits as its context)
    if ((i64)p.w * p.h < 64) return 0;
    const sz W = (sz)p.w * 8, H = (sz)p.h * 8;
    i16* pc = (i16*)mem_alloc(W * H * sizeof(i16));
    i16* pk = (i16*)mem_alloc(W * H * sizeof(i16));
    for (int by = 0; by < p.h; by++) {
      j_row_pixels(p.coef + (sz)by * p.w * 64, p.q, p.w, pc + (sz)by * 8 * W);
      j_row_pixels(kp[0] + (sz)by * p.w * 64, kp_q[0], p.w, pk + (sz)by * 8 * W);
    }
    // (blocks of pixels apart past the range, damage's garbage, left out of
    // the tests: under -1/2 or over 3/2 of it)
    u8* bad = tp_bad(pc, p.w, p.h);
    // a block before the cut (its DC coded), not bad
    auto live = [&](int bx, int by) { return (!p.cut_on || !p.cut_dc || p.cut_mcu(bx, by) < p.cut_k) && (!bad || !bad[(sz)by * p.w + bx]) && !p.gap_dead(bx, by); };
    {
      u8* bk = tp_bad(pk, p.w, p.h);
      const bool apart = tmp_far(pc, pk, W, H, bk, live);
      mem_free(bk);
      if (apart) {
        mem_free(pc), mem_free(pk), mem_free(bad);
        return 0;
      }
    }
    int mx = 0, my = 0;
    j_motion(pc, pk, (int)W, (int)H, mx, my);
    // version 49: a tone curve, each component's, if the luma's takes its
    // pixels 1/10 nearer (tn_fit(), at whole pixels); the luma's pixels
    // through it
    if (ji_prec >= 8) {
      tn_init(ji_prec);
      // (the bits of this part's blocks' differences from pixels px moved
      // by (vx, vy), requantized; px null the kept blocks as they are)
      auto dbits = [&](const i16* px, int vx, int vy) -> i64 {
        i64 n = 0;
        short* m = (short*)mem_alloc((sz)p.w * 64 * sizeof(short));
        for (int by = 0; by < p.h; by++) {
          const short* v = kp[0] + (sz)by * p.w * 64;
          if (px) j_moved_row([&](int y) { return px + (sz)y * W; }, p.w, p.h, 1, 1, vx, vy, p, by, m), v = m;
          for (int bx = 0; bx < p.w; bx++) {
            if (!live(bx, by)) continue;
            const short *c = p.coef + ((sz)by * p.w + bx) * 64, *k = v + (sz)bx * 64;
            for (int j = 0; j < 64; j++) n += tn_bits(c[j] - k[j]);
          }
        }
        mem_free(m);
        return n;
      };
      const int mx0 = mx, my0 = my;
      // (fitted as the kept part is, at the motion and at the motion of the
      // kept pixels matched to this part's mean and spread, the nearest per
      // pixel taken: an exposure change misleads the motion search, which
      // then runs again on the pixels through the curve)
      i64 r0[2], r1[2];
      tn_pk = tn_fit(p, pc, pk, (int)W, (int)H, 0, 0, 0, r0, bad);
      int nx = mx, ny = my;
      tn_motion(pc, pk, (int)W, (int)H, nx, ny);
      for (int k = 0; k < 2; k++) {
        const int vx = (k ? nx : mx) >> 2, vy = (k ? ny : my) >> 2;
        if ((!vx && !vy) || (k && vx == mx >> 2 && vy == my >> 2)) continue;
        i32 o0[17];
        memcpy(o0, tn_o[0], sizeof o0);
        const bool t1 = tn_fit(p, pc, pk, (int)W, (int)H, vx, vy, 0, r1, bad);
        if (r1[0] * r0[1] < r0[0] * r1[1]) tn_pk = t1, r0[0] = r1[0], r0[1] = r1[1];
        else memcpy(tn_o[0], o0, sizeof o0), tn_set(0);
      }
      // (and the differences' bits without the curve, at the motion found
      // without it)
      const i64 bid = tn_pk ? dbits(tm_sq && !mx0 && !my0 ? nullptr : pk, mx0, my0) : 0;
      if (tn_pk) for (sz i = 0; i < W * H; i++) pk[i] = (i16)tn_map(tn_y[0], pk[i]);
      // (not where the image is darker than the kept part (its DCs' sum)
      // and its blocks' AC coefficients differ from the kept ones scaled by
      // the DCs' gain (tmp_dev()) by under 16/15 the bits they differ from
      // the kept ones through the curve, requantized, by: the model scales
      // them as finely, the requantizing rounds)
      if (tn_pk && tm_sq) {
        i32* d = (i32*)mem_alloc((sz)p.w * p.h * 2 * sizeof(i32));
        short* m = (short*)mem_alloc((sz)p.w * 64 * sizeof(short));
        i64 n = 0, g = 256, lg = 0, lm = 0, sc = 0, sv = 0;
        for (int by = 0; by < p.h; by++)
          for (int bx = 0; bx < p.w; bx++)
            if (live(bx, by)) {
              const sz i = ((sz)by * p.w + bx) * 64;
              d[2 * n] = p.coef[i], d[2 * n + 1] = kp[0][i], n++, sc += p.coef[i], sv += kp[0][i];
            }
        if (n) tmp_dev(d, n, &g);
        for (int by = 0; by < p.h && sc < sv; by++) {
          j_moved_row([&](int y) { return (const i16*)pk + (sz)y * W; }, p.w, p.h, 1, 1, 0, 0, p, by, m);
          for (int bx = 0; bx < p.w; bx++) {
            if (!live(bx, by)) continue;
            const short *c = p.coef + ((sz)by * p.w + bx) * 64, *k = kp[0] + ((sz)by * p.w + bx) * 64, *v = m + (sz)bx * 64;
            for (int j = 1; j < 64; j++) lg += tn_bits(c[j] - (i32)((k[j] * g + 128) >> 8)), lm += tn_bits(c[j] - v[j]);
          }
        }
        mem_free(d), mem_free(m);
        if (sc < sv && 16 * lm >= 15 * lg) {
          tn_pk = false;
          for (int by = 0; by < p.h; by++) j_row_pixels(kp[0] + (sz)by * p.w * 64, kp_q[0], p.w, pk + (sz)by * 8 * W);
        }
      }
      if (tn_pk) {
        mx = my = 0;
        j_motion(pc, pk, (int)W, (int)H, mx, my);
        // (and the curve fitted again at that motion, from the kept pixels,
        // where through the curve they are nearer there than in place, if
        // that takes them nearer)
        const int ox = mx >> 2, oy = my >> 2;
        i64 ra[2], rz[2];
        if (ox || oy) tn_err(p, pc, pk, (int)W, (int)H, ox, oy, ra, bad), tn_err(p, pc, pk, (int)W, (int)H, 0, 0, rz, bad);
        if ((ox || oy) && ra[0] * rz[1] < rz[0] * ra[1]) {
          i16* pu = (i16*)mem_alloc(W * H * sizeof(i16));
          for (int by = 0; by < p.h; by++) j_row_pixels(kp[0] + (sz)by * p.w * 64, kp_q[0], p.w, pu + (sz)by * 8 * W);
          i32 o0[17];
          memcpy(o0, tn_o[0], sizeof o0);
          i64 rb[2];
          tn_fit(p, pc, pu, (int)W, (int)H, ox, oy, 0, rb, bad);
          if (rb[0] * ra[1] < ra[0] * rb[1])
            for (sz i = 0; i < W * H; i++) pk[i] = (i16)tn_map(tn_y[0], pu[i]);
          else memcpy(tn_o[0], o0, sizeof o0), tn_set(0);
          mem_free(pu);
        }
        // (the curve not taken if they take fewer bits without it: garbage
        // a damage decoded, a DC shifted after it, misleads the fit)
        const i64 bc = dbits(pk, mx, my);
        if (bid <= bc) {
          tn_pk = false, mx = mx0, my = my0;
          for (int by = 0; by < p.h; by++) j_row_pixels(kp[0] + (sz)by * p.w * 64, kp_q[0], p.w, pk + (sz)by * 8 * W);
        }
      }
      for (int c = 1; c < npl && tn_pk; c++) {
        const JPlane& q = pl[c];
        const sz Wc = (sz)q.w * 8, Hc = (sz)q.h * 8;
        i16* a = (i16*)mem_alloc(Wc * Hc * sizeof(i16));
        i16* b = (i16*)mem_alloc(Wc * Hc * sizeof(i16));
        for (int by = 0; by < q.h; by++) {
          j_row_pixels(q.coef + (sz)by * q.w * 64, q.q, q.w, a + (sz)by * 8 * Wc);
          j_row_pixels(kp[c] + (sz)by * q.w * 64, kp_q[c], q.w, b + (sz)by * 8 * Wc);
        }
        const int ux = 4 * q.sx, uy = 4 * q.sy;
        u8* bq = tp_bad(a, q.w, q.h);
        tn_fit(q, a, b, (int)Wc, (int)Hc, mx >= 0 ? mx / ux : -((-mx + ux - 1) / ux), my >= 0 ? my / uy : -((-my + uy - 1) / uy), c, nullptr, bq);
        mem_free(a), mem_free(b), mem_free(bq);
      }
    }
    // (K the kept blocks; of other quantization or through the tone curve,
    // their pixels requantized: the context at (0, 0), version 49)
    const short* K = kp[0];
    short* kq = nullptr;
    if (!tm_sq || tn_pk) {
      kq = (short*)mem_alloc((sz)p.w * p.h * 64 * sizeof(short));
      for (int by = 0; by < p.h; by++) j_moved_row([&](int y) { return (const i16*)pk + (sz)y * W; }, p.w, p.h, 1, 1, 0, 0, p, by, kq + (sz)by * p.w * 64);
      K = kq;
    }
    // (st, ss the DCs' differences, la, l0 the AC's sizes; dc the DCs'
    // pairs, this part's and the kept part's)
    auto bits = [](i32 v) -> i64 { return v ? 32 - __builtin_clz(q_abs(v)) : 0; };
    i64 st = 0, ss = 0, nt = 0, ns = 0, la = 0, l0 = 0, lz = 0;
    i32* dc = (i32*)mem_alloc((sz)p.w * p.h * 2 * sizeof(i32));
    for (int by = 0; by < p.h; by++)
      for (int bx = 0; bx < p.w; bx++) {
        if (!live(bx, by)) continue;
        const sz i = ((sz)by * p.w + bx) * 64;
        st += q_abs64((i64)p.coef[i] - K[i]), dc[2 * nt] = p.coef[i], dc[2 * nt + 1] = K[i], nt++, lz += bits((i32)p.coef[i] - K[i]);
        if (bx && live(bx - 1, by)) ss += q_abs64((i64)p.coef[i] - p.coef[i - 64]), ns++;
        for (int j = 1; j < 64; j++) la += bits((i32)p.coef[i + j] - K[i + j]), l0 += bits(p.coef[i + j]);
      }
    if (nt < 64) {
      mem_free(dc), mem_free(pc), mem_free(pk), mem_free(kq), mem_free(bad);
      return 0;
    }
    lz += la;
    i64 lc = lz;  // (the bits of the context taken)
    st = q_min<i64>(st, tmp_dev(dc, nt));
    if (mx || my) {
      short* m = (short*)mem_alloc((sz)p.w * 64 * sizeof(short));
      i64 lt = 0, lm = 0, sm = 0, sn = 0, sl = 0, sk = 0, ma = 0, m0 = 0;
      // (the DCs' test over the blocks the kept part moved covers: those
      // past its edges have no prediction from it, a large motion's many)
      const int ox = mx >> 2, oy = my >> 2;
      auto inside = [&](int bx, int by) { return 8 * bx + ox >= 0 && 8 * bx + ox + 9 <= (int)W && 8 * by + oy >= 0 && 8 * by + oy + 9 <= (int)H; };
      for (int by = 0; by < p.h; by++) {
        j_moved_row([&](int y) { return (const i16*)pk + (sz)y * W; }, p.w, p.h, 1, 1, mx, my, p, by, m);
        for (int bx = 0; bx < p.w; bx++) {
          if (!live(bx, by)) continue;
          const short *c = p.coef + ((sz)by * p.w + bx) * 64, *k = K + ((sz)by * p.w + bx) * 64, *v = m + (sz)bx * 64;
          lt += bits((i32)c[0] - k[0]), lm += bits((i32)c[0] - v[0]);
          for (int j = 1; j < 64; j++) {
            const i64 b = bits((i32)c[j] - v[j]);
            lt += bits((i32)c[j] - k[j]), lm += b, ma += b, m0 += bits(c[j]);
          }
          if (!inside(bx, by)) continue;
          sm += q_abs64((i64)c[0] - v[0]), dc[2 * sn] = c[0], dc[2 * sn + 1] = v[0], sn++;
          if (bx && live(bx - 1, by)) sl += q_abs64((i64)c[0] - c[-64]), sk++;
        }
      }
      mem_free(m);
      if (sn) sm = q_min<i64>(sm, tmp_dev(dc, sn));
      if (8 * lm < 7 * lt && sn >= 256) st = sm, nt = sn, ss = sl, ns = sk, la = ma, l0 = m0, dx = mx, dy = my, lc = lm;
    }
    // version 50: the kept part moved tile by tile (lm_search()), if its
    // blocks' differences take under 19/20 the bits of those of the motion
    // taken, and either the part takes the kept one as context without it
    // or its AC coefficients' differences take under 4/5 their bits (a
    // field fitted to unrelated pixels matches their DCs by chance: the
    // strips of a TIFF image), or under 19/20 in a field of 8 x 8 tiles or
    // more whose blocks' differences take under 10/13 the bits of the
    // motion taken's (a stereo pair's views: 0.81 to 0.95 and 0.57 to
    // 0.75; a TIFF image's tiles of 256 pixels, 0.91 and 0.80 at the
    // least, and its strips of 16 rows a field one tile high); tiles of 16
    // pixels, 32 or 64 for an image of more than 2^12 of them (each's
    // motion costs bits); not searched where the part takes no context and
    // its AC coefficients' differences take over twice their bits (another
    // scene: tile motion won back 1.17 and 1.32 times in video following a
    // subject, never 2)
    const bool on = 10 * st * ns < 7 * ss * nt || (!st && ss) || 20 * la < 19 * l0;
    if (p.sx == 1 && p.sy == 1 && (sz)p.w * p.h >= 64 && (on || la <= 2 * l0)) {
      for (lm_t = 16; lm_t < 64 && ((i64)p.w * 8 + lm_t - 1) / lm_t * (((i64)p.h * 8 + lm_t - 1) / lm_t) > 4096;) lm_t *= 2;
      lm_dim();
      lm_v = (i16*)mem_alloc((sz)lm_nx * lm_ny * 2 * sizeof(i16));
      lm_search(pc, pk, (int)W, (int)H, dx, dy, mx, my, tm_sq && !tn_pk);
      short* m = (short*)mem_alloc((sz)p.w * 64 * sizeof(short));
      i64 ll = 0, sm = 0, sn = 0, sl = 0, sk = 0, ma = 0, m0 = 0, fc = 0;
      for (int by = 0; by < p.h; by++) {
        lm_row([&](int y) { return (const i16*)pk + (sz)y * W; }, p, kp[0], by, m, tm_sq && !tn_pk);
        for (int bx = 0; bx < p.w; bx++) {
          if (!live(bx, by)) continue;
          const short *c = p.coef + ((sz)by * p.w + bx) * 64, *v = m + (sz)bx * 64;
          ll += bits((i32)c[0] - v[0]);
          for (int j = 1; j < 64; j++) {
            const i64 b = bits((i32)c[j] - v[j]);
            ll += b, ma += b, m0 += bits(c[j]);
          }
          sm += q_abs64((i64)c[0] - v[0]), dc[2 * sn] = c[0], dc[2 * sn + 1] = v[0], sn++;
          if (bx && live(bx - 1, by)) sl += q_abs64((i64)c[0] - c[-64]), sk++;
        }
      }
      mem_free(m);
      if (sn) sm = q_min<i64>(sm, tmp_dev(dc, sn));
      // (and the field's motions: a sixteenth per tile of the motion
      // predicted, else a half and a quarter per bit of each difference)
      for (int ty = 0; ty < lm_ny; ty++)
        for (int tx = 0; tx < lm_nx; tx++) {
          int px, py;
          lm_pred(tx, ty, dx, dy, px, py);
          const i16* v = lm_v + 2 * ((sz)ty * lm_nx + tx);
          fc += v[0] == px && v[1] == py ? 1 : 8 + 4 * (tn_bits(v[0] - px) + tn_bits(v[1] - py));
        }
      ll += fc / 16;
      if (20 * ll < 19 * lc && sn >= 256 && (on || 5 * ma < 4 * m0 || (lm_nx >= 8 && lm_ny >= 8 && 20 * ma < 19 * m0 && 13 * ll < 10 * lc))) st = sm, nt = sn, ss = sl, ns = sk, la = ma, l0 = m0, lm_pk = true;
      else mem_free(lm_v), lm_v = nullptr;
    }
    mem_free(dc), mem_free(pc), mem_free(pk), mem_free(kq);
    // (st over nt blocks, ss over ns; DCs the kept part gives exactly where
    // the left neighbours do too, a flat image's, are no gain for the
    // motion's and the curve's cost)
    int r = 10 * st * ns < 7 * ss * nt || (!st && ss) || 20 * la < 19 * l0;
    // (and a part that takes the match model (vo_share()), drawn, not where
    // its blocks' AC coefficients' differences take 17/20 or more the bits
    // of each block's from the nearest of none, the block to its left and
    // the one above: drawn blocks cost few bits without the context, and
    // the kept part's DCs match an unrelated screen's flat ground. Of
    // halves of a chart, 12 and 8.2 % smaller, of a screenshot 6.1 %, 1.27
    // and 0.90 times those bits; the same screens scrolled or a quarter to
    // a half changed 0.18 to 0.59, three quarters 0.68 to 0.80, the same
    // either way within 0.25 % at 0.75 and 0.80; video frames that take
    // the match model 0.80 at most). Less 3/4 of those bits of the blocks
    // equal to the kept ones (where its quantization is the part's): those
    // the kept blocks' flag copies (kb_flag(), version 103) for almost
    // nothing. Of charts and code drawn again with 70 to 95 % of the rows
    // or of 64x64 tiles changed, 10 of 11 the context makes smaller take
    // it (2.5 % smaller; not a chart's 0.4 %), none of 9 it makes larger
    // (0.4 to 4.5 % larger, their equal blocks 7 to 17 % of those bits);
    // nor a chart with half of it changed (5.0 % smaller)
    if (r) {
      i64 vn = 0;
      const i64 vs = vo_share(p, vn);
      if (vn >= kVoMinN && vs >= kVmShare) {
        i64 li = 0, le = 0;
        for (int by = 0; by < p.h; by++)
          for (int bx = 0; bx < p.w; bx++) {
            if (!live(bx, by)) continue;
            const short* c = p.coef + ((sz)by * p.w + bx) * 64;
            i64 b0 = 0, b1 = 0, b2 = 0;
            for (int j = 1; j < 64; j++) {
              b0 += bits(c[j]);
              b1 += bits(bx ? (i32)c[j] - c[j - 64] : c[j]);
              b2 += bits(by ? (i32)c[j] - c[j - (sz)p.w * 64] : c[j]);
            }
            const i64 b = q_min(b0, q_min(b1, b2));
            li += b;
            if (K == kp[0] && !memcmp(c, K + ((sz)by * p.w + bx) * 64, 64 * sizeof *c)) le += b;
          }
        if (20 * la >= 17 * li + 15 * le) r = 0;
      }
    }
    mem_free(bad);
    if (!r && lm_v) mem_free(lm_v), lm_v = nullptr, lm_pk = false;
    return r;
  }
  // the row by of plane c's blocks predicted by the kept part moved
  void tmp_row(int c, int by) {
    if (sc_on) {
      scl[c].row(by, mvrow[c]);
      return;
    }
    const JPlane& p = pl[c];
    const sz W = (sz)p.w * 8;
    auto row = [&](int y) -> const i16* {
      const int kb = y / 8, s = kb % mvn[c];
      i16* r = mvpx[c] + (sz)s * 8 * W;
      if (mvtag[c][s] != kb) {
        j_row_pixels(kp[c] + (sz)kb * p.w * 64, kp_q[c], p.w, r), mvtag[c][s] = kb;
        if (tn_on)
          for (sz i = 0; i < 8 * W; i++) r[i] = (i16)tn_map(tn_y[c], r[i]);
      }
      return r + (sz)(y & 7) * W;
    };
    if (lm_on) lm_row(row, p, kp[c], by, mvrow[c], tm_sq && !tn_on);
    else j_moved_row(row, p.w, p.h, p.sx, p.sy, mv_dx, mv_dy, p, by, mvrow[c]);
  }
  void tmp_close() {
    sc_on = false;
    if (lm_v) mem_free(lm_v), lm_v = nullptr;
    lm_on = lm_pk = false;
    for (int c = 0; c < 4; c++) {
      scl[c].Quit();
      if (mvpx[c]) mem_free(mvpx[c]), mvpx[c] = nullptr;
      if (mvtag[c]) mem_free(mvtag[c]), mvtag[c] = nullptr;
      if (mvrow[c]) mem_free(mvrow[c]), mvrow[c] = nullptr;
    }
  }
  // In place, a w x h matrix of e shorts each (e 64: blocks, each
  // transposed too; 1: samples), row by row, transposed (to h x w):
  // element i (y w + x) goes to x h + y, i h mod (w h - 1), so each takes
  // the one at its position w mod (w h - 1), along the cycles, a bit a
  // position marking those moved (version 19: a plane coded transposed,
  // PjCoro::code_tr(), and a kept part, kept_orient(): no second copy)
  static void transpose_in(short* p, int w, int h, int e) {
    const u64 n = (u64)w * h;
    if (n < 2) {
      if (n && e == 64) blk_tr(p, p);
      return;
    }
    u8* seen = (u8*)mem_alloc((sz)(n + 7) / 8);
    memset(seen, 0, (sz)(n + 7) / 8);
    short t[64];
    auto put = [&](short* d, const short* s) {
      if (e == 64) blk_tr(d, s);
      else d[0] = s[0];
    };
    for (u64 s = 0; s < n; s++) {
      if (seen[s >> 3] >> (s & 7) & 1) continue;
      memcpy(t, p + s * e, (sz)e * sizeof(short));
      u64 cur = s;
      for (;;) {
        seen[cur >> 3] |= (u8)(1 << (cur & 7));
        const u64 src = cur == n - 1 ? cur : cur * (u64)w % (n - 1);
        if (src == s) {
          put(p + cur * e, t);
          break;
        }
        put(p + cur * e, p + src * e);
        cur = src;
      }
    }
    mem_free(seen);
  }
  // a block transposed: (u, v) to (v, u) (d may be s)
  static void blk_tr(short* d, const short* s) {
    short o[64];
    for (int r = 0; r < 8; r++)
      for (int c = 0; c < 8; c++) o[c * 8 + r] = s[r * 8 + c];
    memcpy(d, o, sizeof o);
  }
  // version 19: the kept part in the layout of the part coded next, tr
  // (transposed, PjCoro::code_tr()) or not: transposed if it is in the
  // other (a burst of portraits takes the photograph before as context, as
  // a camera's preview after one does)
  void kept_orient(bool tr) {
    if (kp_tr == tr) return;
    kp_tr = tr;
    auto sw = [](auto& a, auto& b) {
      auto x = a;
      a = b, b = x;
    };
    for (int c = 0; c < kp_nc; c++) {
      kp_own(c);
      if (kp_mode == 1) transpose_in(kp[c], kp_w[c], kp_h[c], 64);
      else transpose_in(kp[c], kp_pw[c], kp_ph[c], 1), sw(kp_pw[c], kp_ph[c]);
      i32 q[64];
      for (int k = 0; k < 64; k++) q[k] = kp_q[c][(k & 7) * 8 + (k >> 3)];
      memcpy(kp_q[c], q, sizeof q);
      sw(kp_w[c], kp_h[c]), sw(kp_sx[c], kp_sy[c]), sw(kp_rw[c], kp_rh[c]);
      sw(kp_ux[c], kp_uy[c]), sw(kp_cw[c], kp_ch[c]);
    }
  }
  // version 55: the kept part (its coefficients, mode 1) taken through a
  // lossless transform t, as jpegtran's turn it: bit 0 transposed, then bit
  // 1 mirrored left to right, then bit 2 top to bottom (-flip horizontal 2,
  // -flip vertical 4, -rotate 180 6, -transpose 1, -rotate 90 3, -rotate
  // 270 5, -transverse 7). A mirror moves the plane's blocks of whole
  // iMCUs (kp_cw, kp_ch: those of a partial iMCU at the edge stay, as
  // jpegtran leaves them, or cuts them off with -trim) and negates their
  // coefficients of odd frequency across it. Whether t gives the kept
  // planes this part's sampling and its size or larger:
  bool kt_fits(int t) const { return kt_fits_of(kt_kept(), kt_cur(), t); }
  // a part's planes as kt_fits_of(), kt_pick_of() and kc_max_of() take
  // them: the kept part's (kt_kept()), this part's (kt_cur()) or (version
  // 110's earlier images, compressing: PjCoro::ref_keep()) an image's
  // (kt_of())
  struct KtPart {
    int n, w[4], h[4], sx[4], sy[4], ux[4], uy[4], cw[4], ch[4];
    const short* luma;  // (its coefficients)
    i32 q0;             // (its DC's step)
  };
  KtPart kt_kept() const {
    KtPart k;
    k.n = kp_nc, k.luma = kp[0], k.q0 = kp_q[0][0];
    for (int c = 0; c < 4; c++)
      k.w[c] = kp_w[c], k.h[c] = kp_h[c], k.sx[c] = kp_sx[c], k.sy[c] = kp_sy[c], k.ux[c] = kp_ux[c], k.uy[c] = kp_uy[c], k.cw[c] = kp_cw[c], k.ch[c] = kp_ch[c];
    return k;
  }
  KtPart kt_cur() const {
    KtPart u;
    u.n = npl, u.luma = pl[0].coef, u.q0 = pl[0].q[0];
    for (int c = 0; c < 4; c++)
      u.w[c] = c < npl ? pl[c].w : 0, u.h[c] = c < npl ? pl[c].h : 0, u.sx[c] = c < npl ? pl[c].sx : 0, u.sy[c] = c < npl ? pl[c].sy : 0,
      u.ux[c] = cur_ux[c], u.uy[c] = cur_uy[c], u.cw[c] = cur_cw[c], u.ch[c] = cur_ch[c];
    return u;
  }
  // (the planes coef of ji, as kp_set() keeps them)
  template <class JI>
  static KtPart kt_of(const JI& ji, short* const* coef) {
    KtPart u;
    const bool one = ji.nc == 1;
    u.n = ji.nc, u.luma = coef[0], u.q0 = (ji.q[0][0] > 0 ? ji.q[0][0] : 1) << ji.sh[0][0];
    for (int c = 0; c < 4; c++) {
      u.w[c] = u.h[c] = u.sx[c] = u.sy[c] = u.ux[c] = u.uy[c] = u.cw[c] = u.ch[c] = 0;
      if (c >= ji.nc) continue;
      u.w[c] = ji.pw[c], u.h[c] = ji.ph[c];
      u.sx[c] = ji.hs[0] / ji.hs[c] > 1 ? ji.hs[0] / ji.hs[c] : 1;
      u.sy[c] = ji.vs[0] / ji.vs[c] > 1 ? ji.vs[0] / ji.vs[c] : 1;
      u.ux[c] = one ? 1 : ji.hs[c], u.uy[c] = one ? 1 : ji.vs[c];
      u.cw[c] = q_min(ji.X / (8 * (one ? 1 : ji.maxh)) * u.ux[c], u.w[c]);
      u.ch[c] = q_min(ji.Y / (8 * (one ? 1 : ji.maxv)) * u.uy[c], u.h[c]);
    }
    return u;
  }
  // whether t takes k's planes to u's sampling and its size or larger
  static bool kt_fits_of(const KtPart& k, const KtPart& u, int t) {
    const bool T = t & 1;
    for (int c = 0; c < u.n; c++) {
      if ((T ? k.h[c] : k.w[c]) < u.w[c] || (T ? k.w[c] : k.h[c]) < u.h[c] || (T ? k.sy[c] : k.sx[c]) != u.sx[c] || (T ? k.sx[c] : k.sy[c]) != u.sy[c] ||
          (T ? k.uy[c] : k.ux[c]) != u.ux[c] || (T ? k.ux[c] : k.uy[c]) != u.uy[c])
        return false;
    }
    return true;
  }
  // the kept block t puts at block (x, y) of a plane w x h (cw x ch of
  // whole iMCUs) after it: its index in the plane before
  static sz kt_src(int t, int x, int y, int w, int h, int cw, int ch) {
    if ((t & 4) && y < ch) y = ch - 1 - y;
    if ((t & 2) && x < cw) x = cw - 1 - x;
    return t & 1 ? (sz)x * h + y : (sz)y * w + x;
  }
  void kt_apply(int t) {
    auto sw = [](auto& a, auto& b) {
      auto x = a;
      a = b, b = x;
    };
    for (int c = 0; c < kp_nc; c++) {
      kp_own(c);
      if (t & 1) {
        transpose_in(kp[c], kp_w[c], kp_h[c], 64);
        i32 q[64];
        for (int k = 0; k < 64; k++) q[k] = kp_q[c][(k & 7) * 8 + (k >> 3)];
        memcpy(kp_q[c], q, sizeof q);
        sw(kp_w[c], kp_h[c]), sw(kp_sx[c], kp_sy[c]), sw(kp_rw[c], kp_rh[c]);
        sw(kp_ux[c], kp_uy[c]), sw(kp_cw[c], kp_ch[c]);
      }
      const int w = kp_w[c], cw = kp_cw[c], ch = kp_ch[c];
      short* b = kp[c];
      short tmp[64];
      if (t & 2)
        for (int y = 0; y < kp_h[c]; y++) {
          short* r = b + (sz)y * w * 64;
          for (int x = 0; x < cw / 2; x++) {
            memcpy(tmp, r + (sz)x * 64, sizeof tmp);
            memcpy(r + (sz)x * 64, r + (sz)(cw - 1 - x) * 64, sizeof tmp);
            memcpy(r + (sz)(cw - 1 - x) * 64, tmp, sizeof tmp);
          }
          for (int x = 0; x < cw; x++)
            for (int k = 1; k < 64; k += 2) r[(sz)x * 64 + k] = (short)-r[(sz)x * 64 + k];
        }
      if (t & 4) {
        for (int y = 0; y < ch / 2; y++) {
          short *r0 = b + (sz)y * w * 64, *r1 = b + (sz)(ch - 1 - y) * w * 64;
          for (sz i = 0; i < (sz)w * 64; i++) {
            const short v = r0[i];
            r0[i] = r1[i], r1[i] = v;
          }
        }
        for (int y = 0; y < ch; y++)
          for (int x = 0; x < w; x++)
            for (int k = 8; k < 64; k += (k & 7) == 7 ? 9 : 1) b[((sz)y * w + x) * 64 + k] = (short)-b[((sz)y * w + x) * 64 + k];
      }
    }
  }
  // version 56: of the kept part (its coefficients, of more components
  // than this gray part) its luma alone, as a gray image's: of iMCUs of a
  // block (as jpegtran's -grayscale turns or cuts it), then a gray part's
  // context as a kept gray part is (its first component's sampling the
  // largest, the compressor's choice: PjCoro::gray_in())
  void kp_luma() {
    for (int c = 1; c < kp_nc; c++) kp_drop(kp[c]);
    kp_nc = 1;
    kp_ux[0] = kp_uy[0] = 1;
    kp_cw[0] = (int)q_min<i64>(kp_rw[0] / 8, kp_w[0]), kp_ch[0] = (int)q_min<i64>(kp_rh[0] / 8, kp_h[0]);
  }
  // version 58: the centred rectangle of the kept part of this part's
  // shape, the largest (in its luma's real pixels: x, y, width, height), as
  // a thumbnail cut to a square or other sides takes it
  void ks_default(i64* r) const {
    const i64 kw = kp_rw[0], kh = kp_rh[0], w = cur_rw[0], h = cur_rh[0];
    if ((u64)w * (u64)kh <= (u64)h * (u64)kw) {
      r[3] = kh, r[2] = q_clamp<i64>((kh * w + h / 2) / h, 1, kw), r[1] = 0, r[0] = (kw - r[2]) / 2;
    } else {
      r[2] = kw, r[3] = q_clamp<i64>((kw * h + w / 2) / w, 1, kh), r[0] = 0, r[1] = (kh - r[3]) / 2;
    }
  }
  // the rectangle ks_r in plane c's real pixels (within the plane where
  // ks_r is within the kept part)
  void ks_plane(int c, i64* r) const {
    const i64 a = kp_rw[c], b = kp_rh[c], A = kp_rw[0], B = kp_rh[0];
    r[0] = ks_r[0] * a / A, r[1] = ks_r[1] * b / B;
    r[2] = (ks_r[2] * a + A / 2) / A, r[3] = (ks_r[3] * b + B / 2) / B;
    if (ks_in(ks_r)) r[2] = q_clamp<i64>(r[2], 1, a - r[0]), r[3] = q_clamp<i64>(r[3], 1, b - r[1]);
    else r[2] = q_max<i64>(r[2], 1), r[3] = q_max<i64>(r[3], 1);
  }
  // whether the rectangle r (in the kept part's luma's real pixels) is
  // within the kept part (version 58); or else (version 59) around it or
  // past one of its edges, overlapping it, up to 4 times its size (a
  // photograph's square thumbnail kept for its sizes after it, the centre
  // of each: PjCoro::centre_of_next())
  bool ks_in(const i64* r) const { return r[0] >= 0 && r[1] >= 0 && r[0] + r[2] <= kp_rw[0] && r[1] + r[3] <= kp_rh[0]; }
  bool ks_valid(const i64* r) const {
    if (r[2] < 1 || r[3] < 1) return false;
    if (ks_in(r)) return true;
    const i64 kw = kp_rw[0], kh = kp_rh[0];
    return r[2] <= 4 * kw && r[3] <= 4 * kh && r[0] > -r[2] && r[0] < kw && r[1] > -r[3] && r[1] < kh;
  }
  // compressing: the luma blocks of this part the kept part covers whole,
  // taken as the rectangle c: columns cv[0] to cv[1] - 1, rows cv[2] to
  // cv[3] - 1
  void ks_cover(const i64* c, i64* cv) const {
    const JPlane& p = pl[0];
    const i64 W = cur_rw[0], H = cur_rh[0], kw = kp_rw[0], kh = kp_rh[0];
    cv[0] = 0, cv[1] = p.w, cv[2] = 0, cv[3] = p.h;
    if (c[0] < 0) cv[0] = ((-c[0] * W + c[2] - 1) / c[2] + 7) / 8;
    if (c[0] + c[2] > kw) cv[1] = (kw - c[0]) * W / c[2] / 8;
    if (c[1] < 0) cv[2] = ((-c[1] * H + c[3] - 1) / c[3] + 7) / 8;
    if (c[1] + c[3] > kh) cv[3] = (kh - c[1]) * H / c[3] / 8;
  }
  // version 58: a part not of the kept part's shape (a thumbnail cut to a
  // square, or to other sides, after the photograph) takes a rectangle of
  // its pixels resampled to its size: where scaled_open() can take it,
  // ctl(kCtlKsc) 1 if it does (the compressor's choice, ks_pick()), then
  // the rectangle (in the kept part's luma's real pixels), each of x, y,
  // width and height as its difference from ks_default()'s (kCtlKsX,
  // kCtlKsY, kCtlKsW, kCtlKsH: 2d, or -2d - 1 if negative); kept blocks
  // made pixels (kp_pixels()), then as scaled_open(). Version 112: a part
  // of its shape (shape) smaller than it (a crop of the photograph, cut off
  // its block lines, saved again) likewise, ctl(kCtlKss) for kCtlKsc
  void ks_open(bool shape = false) {
    const int nk = kp_nc < npl ? kp_nc : npl;
    if (!(kp_nc == npl || nk == 1) || kp_rw[0] <= 0 || kp_rh[0] <= 0) return;
    for (int c = 0; c < nk; c++)
      if (cur_rw[c] <= 0 || cur_rh[c] <= 0) return;
    i64 d[4], r[4];
    ks_default(d);
    memcpy(r, d, sizeof r);
    int on = ENC ? ks_pick(r, shape) : 0;
    if (on && !ks_valid(r)) on = 0;
    on = (int)this->ctl(shape ? kCtlKss : kCtlKsc, on);
    if (on < 0 || on > 1) err_raise("corrupt stream: a part's rectangle flag %d", on);
    if (!on) return;
    for (int i = 0; i < 4; i++) {
      const i64 v = r[i] - d[i];
      const i64 z = this->ctl(kCtlKsX + i, v >= 0 ? 2 * v : -2 * v - 1);
      if (z < 0 || z > ((i64)1 << 20)) err_raise("corrupt stream: a part's rectangle %lld", (long long)z);
      r[i] = d[i] + (z & 1 ? -(z + 1) / 2 : z / 2);
    }
    if (!ks_valid(r))
      err_raise("corrupt stream: a part's rectangle %lld %lld %lld %lld", (long long)r[0], (long long)r[1], (long long)r[2], (long long)r[3]);
    memcpy(ks_r, r, sizeof r);
    ks_on = true;
    if (kp_mode == 1) kp_pixels();
    scaled_open();
  }
  // compressing: the rectangle (r: ks_default()'s, in) whose luma resampled
  // (kernel 0) differs from this part's by the fewest bits (their sizes',
  // over every 4th row of blocks, of 64 rows or more): of the centred one,
  // it moved 1/4, 1/2, 1, 2 of this part's pixels either way along the
  // side it is cut on, at either end, and the whole; version 59, where the
  // kept part is no larger than this one: the rectangle of this one's
  // shape around it, it the centre; and whether to take it (tmp_dc_pick(),
  // of the blocks the kept part covers). A part of its shape (shape): only
  // the place its thumbnail found (ks_hint), and it taken where its bits
  // are fewer than the whole's by 1/16
  int ks_pick(i64* r, bool shape) {
    // (not where the rectangle is less than 1/4 of this part's size: a
    // thumbnail before the photograph)
    if (r[2] * 4 < cur_rw[0] || r[3] * 4 < cur_rh[0]) return 0;
    const bool hint = ks_hint_on && ks_hint[2] == cur_rw[0] && ks_hint[3] == cur_rh[0] && ks_hint[4] >= cur_rw[0] && ks_hint[5] >= cur_rh[0] && ks_hint[4] <= kp_rw[0] && ks_hint[5] <= kp_rh[0];
    if (shape && !hint) return 0;
    const JPlane& p = pl[0];
    const i16* px = (const i16*)kp[0];
    int pw = kp_pw[0], ph = kp_ph[0], s = kp_s;
    i16* tmp = nullptr;
    if (kp_mode == 1) {  // (the kept blocks' pixels)
      pw = kp_w[0] * 8, ph = kp_h[0] * 8, s = 0;
      tmp = (i16*)mem_alloc((sz)pw * ph * sizeof(i16));
      for (int by = 0; by < kp_h[0]; by++) j_row_pixels(kp[0] + (sz)by * kp_w[0] * 64, kp_q[0], kp_w[0], tmp + (sz)by * 8 * pw);
      px = tmp;
    }
    const i64 kw = kp_rw[0], kh = kp_rh[0];
    const bool ax = r[2] < kw;  // (cut across)
    const i64 f4 = ax ? (r[2] * 4 + cur_rw[0] / 2) / cur_rw[0] : (r[3] * 4 + cur_rh[0] / 2) / cur_rh[0];  // (4 of this part's pixels)
    i64 cand[13][4];
    int nc = 0;
    auto add = [&](i64 o) {
      i64* c = cand[nc];
      memcpy(c, r, 4 * sizeof(i64));
      i64& v = c[ax ? 0 : 1];
      const i64 lim = ax ? kw - c[2] : kh - c[3];
      v = q_clamp<i64>(o, 0, lim);
      for (int k = 0; k < nc; k++)
        if (!memcmp(cand[k], c, 4 * sizeof(i64))) return;
      nc++;
    };
    const i64 o0 = ax ? r[0] : r[1];
    add(o0);
    for (int k = 1; k <= 8; k *= 2) add(o0 - (f4 * k + 8) / 16), add(o0 + (f4 * k + 8) / 16);
    add(0), add(ax ? kw - r[2] : kh - r[3]);
    cand[nc][0] = 0, cand[nc][1] = 0, cand[nc][2] = kw, cand[nc][3] = kh, nc++;
    if (kw <= cur_rw[0] && kh <= cur_rh[0]) {
      i64* c = cand[nc];
      const i64 w = cur_rw[0], h = cur_rh[0];
      if ((u64)w * (u64)kh > (u64)h * (u64)kw) c[3] = kh, c[2] = (kh * w + h / 2) / h, c[1] = 0, c[0] = -(c[2] - kw) / 2;
      else c[2] = kw, c[3] = (kw * h + w / 2) / w, c[0] = 0, c[1] = -(c[3] - kh) / 2;
      if (ks_valid(c)) nc++;
    }
    const sz rn = (sz)p.w * 64;
    short* row = (short*)mem_alloc(rn * sizeof(short));
    const int bs = p.h >= 64 ? 4 : 1;
    short* dcb = (short*)mem_alloc((sz)p.w * p.h * 2 * sizeof(short));
    short* dc[2] = {dcb, dcb + (sz)p.w * p.h};
    i64 best = -1;
    i64 rb[4];
    // (the bits of rectangle c, its DCs into dc[1]; made dc[0] and rb if
    // fewest so far)
    auto cost = [&](const i64* c) {
      JScaler sc;
      sc.Init();
      sc.open(px, pw, ph, s, kw, kh, cur_rw[0], cur_rh[0], p.w, p.h, p.q, 0, c);
      i64 l = 0;
      for (int by = 0; by < p.h; by += bs) {
        sc.row(by, row);
        const short* f = p.coef + (sz)by * rn;
        for (sz j = 0; j < rn; j++) {
          const u32 d = q_abs((i32)f[j] - row[j]);
          l += d ? 32 - __builtin_clz(d) : 0;
        }
        for (int bx = 0; bx < p.w; bx++) dc[1][(sz)by * p.w + bx] = row[(sz)bx * 64];
      }
      sc.Quit();
      if (best < 0 || l < best) {
        short* t = dc[0];
        best = l, dc[0] = dc[1], dc[1] = t;
        memcpy(rb, c, sizeof rb);
      }
      return l;
    };
    const i64 whole[4] = {0, 0, kw, kh};
    const i64 lw = shape ? cost(whole) : 0;
    if (!shape)
      for (int i = 0; i < nc; i++) cost(cand[i]);
    // (a crop of the kept part, resized or not, its place and sides there
    // found by thumbnail, PjCoro::ref_find(): the place whose pixels differ
    // least from this part's luma's, the sum of their differences at every
    // 8th pixel of every 8th row (the kept pixel nearest each), at every
    // 2nd place within 1/16 of the kept part's sides of it, and, resized,
    // at sides 1/64 apart, up to 4/64 either way; then at every 4th, the
    // places within 2 of the nearest, and, resized, sides 1/128 either way)
    if (hint) {
      const i64 W = cur_rw[0], H = cur_rh[0], cw = (i64)p.w * 8;
      i16* cur = (i16*)mem_alloc((sz)cw * p.h * 8 * sizeof(i16));
      for (int by = 0; by < p.h; by++) j_row_pixels(p.coef + (sz)by * rn, p.q, p.w, cur + (sz)by * 8 * cw);
      i64* xm = (i64*)mem_alloc((sz)(W + H) * sizeof(i64));
      i64* ym = xm + W;
      auto sad = [&](i64 ox, i64 oy, i64 rw, i64 rh, int st) {
        for (i64 x = st / 2; x < W; x += st) xm[x] = q_min<i64>((ox + (2 * x + 1) * rw / (2 * W)) >> s, pw - 1);
        for (i64 y = st / 2; y < H; y += st) ym[y] = q_min<i64>((oy + (2 * y + 1) * rh / (2 * H)) >> s, ph - 1);
        i64 l = 0;
        for (i64 y = st / 2; y < H; y += st) {
          const i16 *a = cur + (sz)y * cw, *b = px + (sz)ym[y] * pw;
          for (i64 x = st / 2; x < W; x += st) l += q_abs((i32)a[x] - b[xm[x]]);
        }
        return l;
      };
      const i64 hw = ks_hint[4], hh = ks_hint[5], rx = kw / 16, ry = kh / 16;
      const bool rsz = hw != W || hh != H;
      i64 bx = q_clamp<i64>(ks_hint[0], 0, kw - hw), by = q_clamp<i64>(ks_hint[1], 0, kh - hh), bw = hw, bh = hh, bl = -1;
      const i64 hx = bx, hy = by;
      for (int k = rsz ? -4 : 0; k <= (rsz ? 4 : 0); k++) {
        const i64 rw = (hw * (64 + k) + 32) / 64, rh = (hh * (64 + k) + 32) / 64;
        if (rw < W || rh < H || rw > kw || rh > kh) continue;
        for (i64 oy = q_max<i64>(hy - ry, 0); oy <= q_min<i64>(hy + ry, kh - rh); oy += 2)
          for (i64 ox = q_max<i64>(hx - rx, 0); ox <= q_min<i64>(hx + rx, kw - rw); ox += 2) {
            const i64 l = sad(ox, oy, rw, rh, 8);
            if (bl < 0 || l < bl) bl = l, bx = ox, by = oy, bw = rw, bh = rh;
          }
      }
      const i64 x0 = bx, y0 = by, w0 = bw, h0 = bh;
      bl = -1;
      for (int k = rsz ? -1 : 0; k <= (rsz ? 1 : 0); k++) {
        const i64 rw = (w0 * (128 + k) + 64) / 128, rh = (h0 * (128 + k) + 64) / 128;
        if (rw < W || rh < H || rw > kw || rh > kh) continue;
        for (i64 oy = q_max<i64>(y0 - 2, 0); oy <= q_min<i64>(y0 + 2, kh - rh); oy++)
          for (i64 ox = q_max<i64>(x0 - 2, 0); ox <= q_min<i64>(x0 + 2, kw - rw); ox++) {
            const i64 l = sad(ox, oy, rw, rh, 4);
            if (bl < 0 || l < bl) bl = l, bx = ox, by = oy, bw = rw, bh = rh;
          }
      }
      mem_free(xm);
      // (resized, then by the kept pixels' means over the rectangles that
      // 4 x 4 cells of this part's pixels take, exactly, from their sums
      // over a window (I, mod 2^32): the place within 2, then the sides
      // within 2 about the same centre, the height within 1 of the width's
      // ratio, while either moves, 4 times at most)
      if (rsz) {
        const i64 mx = rx + 2 * hw / 32 + 16, my = ry + 2 * hh / 32 + 16;
        const i64 wx0 = q_max<i64>(bx - mx, 0) >> s, wy0 = q_max<i64>(by - my, 0) >> s;
        const i64 wx1 = q_min<i64>(((bx + bw + mx) >> s) + 2, pw), wy1 = q_min<i64>(((by + bh + my) >> s) + 2, ph);
        const sz sw = (sz)(wx1 - wx0) + 1, sh = (sz)(wy1 - wy0) + 1;
        const i64 nx = W / 4, ny = H / 4;
        if (sw * sh <= ((sz)1 << 25) && nx >= 4 && ny >= 4) {
          u32* I = (u32*)mem_alloc(sw * sh * sizeof(u32));
          memset(I, 0, sw * sizeof(u32));
          for (sz y = 1; y < sh; y++) {
            const i16* f = px + (sz)(wy0 + y - 1) * pw + wx0;
            u32* o = I + y * sw;
            u32 run = 0;
            o[0] = 0;
            for (sz x = 1; x < sw; x++) run += (u32)(i32)f[x - 1], o[x] = o[x - sw] + run;
          }
          i32* A = (i32*)mem_alloc((sz)nx * ny * sizeof(i32));
          for (i64 cy = 0; cy < ny; cy++)
            for (i64 cx = 0; cx < nx; cx++) {
              i32 t = 0;
              for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++) t += cur[(sz)(4 * cy + y) * cw + 4 * cx + x];
              A[cy * nx + cx] = t;
            }
          const int st = nx * ny > 4096 ? 2 : 1;
          i64* U = (i64*)mem_alloc((sz)(nx + ny + 2) * sizeof(i64));
          i64* V = U + nx + 1;
          const i64 lu = (i64)(sw - 1) * 256, lv = (i64)(sh - 1) * 256;
          // (I at u, v, in 256ths of the window's pixels: its sum below the
          // corner's pixel, mod 2^32, and the rest in 65536ths)
          auto corner = [&](i64 u, i64 v, u32& b, i64& f) {
            i64 i = u >> 8, j = v >> 8, fu = u & 255, fv = v & 255;
            if (i >= (i64)sw - 1) i = (i64)sw - 2, fu = 256;
            if (j >= (i64)sh - 1) j = (i64)sh - 2, fv = 256;
            const u32 *r0 = I + (sz)j * sw + i, *r1 = r0 + sw;
            b = r0[0];
            f = fu * 256 * (i32)(r0[1] - r0[0]) + fv * 256 * (i32)(r1[0] - r0[0]) + fu * fv * (i32)(r1[1] - r1[0] - r0[1] + r0[0]);
          };
          auto bsad = [&](i64 ox, i64 oy, i64 rw, i64 rh) {
            for (i64 k = 0; k <= nx; k++) U[k] = q_clamp<i64>(((ox * W + 4 * k * rw) * 256) / (W << s) - wx0 * 256, 0, lu);
            for (i64 k = 0; k <= ny; k++) V[k] = q_clamp<i64>(((oy * H + 4 * k * rh) * 256) / (H << s) - wy0 * 256, 0, lv);
            i64 l = 0, ar = 0;
            for (i64 cy = 0; cy < ny; cy += st)
              for (i64 cx = 0; cx < nx; cx += st) {
                u32 b00, b10, b01, b11;
                i64 f00, f10, f01, f11;
                corner(U[cx], V[cy], b00, f00), corner(U[cx + 1], V[cy], b10, f10);
                corner(U[cx], V[cy + 1], b01, f01), corner(U[cx + 1], V[cy + 1], b11, f11);
                const i64 box = (i64)(i32)(b11 - b10 - b01 + b00) * 65536 + (f11 - f10 - f01 + f00);
                const i64 a = (U[cx + 1] - U[cx]) * (V[cy + 1] - V[cy]);
                l += q_abs64(16 * box - (i64)A[cy * nx + cx] * a), ar += a;
              }
            return ar ? l * 256 / (ar >> 8 | 1) : (i64)-1;
          };
          auto fits = [&](i64 ox, i64 oy, i64 rw, i64 rh) { return ox >= 0 && oy >= 0 && rw >= W && rh >= H && ox + rw <= kw && oy + rh <= kh; };
          i64 bb = bsad(bx, by, bw, bh);
          for (int it = 0, moved = 1; moved && it < 4; it++) {
            moved = 0;
            const i64 x0 = bx, y0 = by;
            for (i64 oy = y0 - 2; oy <= y0 + 2; oy++)
              for (i64 ox = x0 - 2; ox <= x0 + 2; ox++)
                if ((ox != x0 || oy != y0) && fits(ox, oy, bw, bh)) {
                  const i64 l = bsad(ox, oy, bw, bh);
                  if (l >= 0 && l < bb) bb = l, bx = ox, by = oy, moved = 1;
                }
            const i64 cx2 = 2 * bx + bw, cy2 = 2 * by + bh, w0 = bw, h0 = bh;
            for (i64 rw = w0 - 2; rw <= w0 + 2; rw++) {
              const i64 ra = (rw * h0 + w0 / 2) / w0;
              for (i64 rh = ra - 1; rh <= ra + 1; rh++) {
                const i64 ox = (cx2 - rw) / 2, oy = (cy2 - rh) / 2;
                if ((rw == w0 && rh == h0) || !fits(ox, oy, rw, rh)) continue;
                const i64 l = bsad(ox, oy, rw, rh);
                if (l >= 0 && l < bb) bb = l, bx = ox, by = oy, bw = rw, bh = rh, moved = 1;
              }
            }
          }
          mem_free(U), mem_free(A), mem_free(I);
        }
      }
      mem_free(cur);
      i64 c[4] = {bx, by, bw, bh};
      i64 lc = cost(c);
      // (resized, then the rectangle by bits: each of its four moved by a
      // pixel, its sides both by one, its left or top edge alone by one,
      // while that takes fewer, 8 moves at most)
      for (int it = 0, moved = rsz; moved && it < 8; it++) {
        moved = 0;
        static constexpr int kd[14][4] = {{-1, 0, 0, 0}, {1, 0, 0, 0}, {0, -1, 0, 0}, {0, 1, 0, 0}, {0, 0, -1, 0}, {0, 0, 1, 0}, {0, 0, 0, -1}, {0, 0, 0, 1}, {0, 0, -1, -1}, {0, 0, 1, 1}, {1, 0, -1, 0}, {-1, 0, 1, 0}, {0, 1, 0, -1}, {0, -1, 0, 1}};
        for (int m = 0; m < 14 && !moved; m++) {
          i64 t[4] = {c[0] + kd[m][0], c[1] + kd[m][1], c[2] + kd[m][2], c[3] + kd[m][3]};
          if (t[0] < 0 || t[1] < 0 || t[2] < W || t[3] < H || t[0] + t[2] > kw || t[1] + t[3] > kh) continue;
          const i64 l = cost(t);
          if (l < lc) lc = l, memcpy(c, t, sizeof c), moved = 1;
        }
      }
    }
    i64 cv[4];
    ks_cover(rb, cv);
    const int on = shape ? best * 16 < lw * 15 : tmp_dc_pick(dc[0], bs, cv);
    memcpy(r, rb, 4 * sizeof(i64));
    mem_free(dcb), mem_free(row);
    if (tmp) mem_free(tmp);
    return on;
  }
  // version 102: the kept part held while an image's nested images are
  // coded (a photograph's thumbnail, which takes its pixels, kp_pixels(),
  // or cuts or turns it), and given back as it was before each (kp_back())
  // and after them: the image after their image then finds it as their
  // image left it (a photograph twice, each with its thumbnail: the second
  // takes the first's coefficients, a copy of them, kCtlSame). Its buffers
  // are not freed while it is held (kp_drop()), and copied before they are
  // changed in place (kp_own())
  void kp_hold() {
    KpHeld& h = kph_;
    h.nc = kp_nc, h.mode = kp_mode, h.s = kp_s, h.keep_s = keep_s, h.tr = kp_tr;
    for (int c = 0; c < 4; c++) {
      h.p[c] = kp[c], h.w[c] = kp_w[c], h.h[c] = kp_h[c], h.sx[c] = kp_sx[c], h.sy[c] = kp_sy[c];
      h.pw[c] = kp_pw[c], h.ph[c] = kp_ph[c], h.ux[c] = kp_ux[c], h.uy[c] = kp_uy[c], h.cw[c] = kp_cw[c], h.ch[c] = kp_ch[c];
      h.rw[c] = kp_rw[c], h.rh[c] = kp_rh[c];
      memcpy(h.q[c], kp_q[c], sizeof h.q[c]);
    }
    kph_on_ = true;
  }
  bool kp_held(const short* p) const {
    if (!kph_on_) return false;
    for (int c = 0; c < kph_.nc; c++)
      if (kph_.p[c] == p) return true;
    return false;
  }
  void kp_drop(short* p) {
    if (!kp_held(p)) mem_free(p);
  }
  // the kept plane c this state's own, before it is changed in place
  void kp_own(int c) {
    if (!kp_held(kp[c])) return;
    const sz n = kp_mode == 1 ? (sz)kp_w[c] * kp_h[c] * 64 : (sz)kp_pw[c] * kp_ph[c];
    short* o = (short*)mem_alloc(n * sizeof(short));
    memcpy(o, kp[c], n * sizeof(short));
    kp[c] = o;
  }
  void kp_unhold() {
    if (!kph_on_) return;
    kp_back();
    kph_on_ = false;
  }
  void kp_back() {
    if (!kph_on_) return;
    for (int c = 0; c < kp_nc; c++) kp_drop(kp[c]);
    const KpHeld& h = kph_;
    kp_nc = h.nc, kp_mode = h.mode, kp_s = h.s, keep_s = h.keep_s, kp_tr = h.tr;
    for (int c = 0; c < 4; c++) {
      kp[c] = h.p[c], kp_w[c] = h.w[c], kp_h[c] = h.h[c], kp_sx[c] = h.sx[c], kp_sy[c] = h.sy[c];
      kp_pw[c] = h.pw[c], kp_ph[c] = h.ph[c], kp_ux[c] = h.ux[c], kp_uy[c] = h.uy[c], kp_cw[c] = h.cw[c], kp_ch[c] = h.ch[c];
      kp_rw[c] = h.rw[c], kp_rh[c] = h.rh[c];
      memcpy(kp_q[c], h.q[c], sizeof h.q[c]);
    }
  }
  // whether this part has the kept part's shape (its real luma size; as
  // PjCoro::same_shape(): the sides' ratio within 1/16)
  bool kp_shape() const {
    const u64 a = (u64)cur_rw[0] * (u64)kp_rh[0], b = (u64)cur_rh[0] * (u64)kp_rw[0];
    return (a > b ? a - b : b - a) * 16 <= (a > b ? a : b);
  }
  // the kept part's coefficients made its pixels, as tmp_keep(2) keeps a
  // part, reduced 2^s times (j_row_reduced())
  void kp_pixels(int s = 0) {
    const int rs = 8 >> s;
    for (int c = 0; c < kp_nc; c++) {
      kp_pw[c] = (kp_w[c] * 8) >> s, kp_ph[c] = (kp_h[c] * 8) >> s;
      i16* o = (i16*)mem_alloc((sz)kp_pw[c] * kp_ph[c] * sizeof(i16));
      for (int by = 0; by < kp_h[c]; by++) {
        const short* b = kp[c] + (sz)by * kp_w[c] * 64;
        i16* r = o + (sz)by * rs * kp_pw[c];
        if (s) j_row_reduced(b, kp_q[c], kp_w[c], s, r);
        else j_row_pixels(b, kp_q[c], kp_w[c], r);
      }
      kp_drop(kp[c]);
      kp[c] = (short*)o;
    }
    kp_mode = 2, kp_s = s;
  }
  // (version 102) how many times (2^k, k to 3) the kept part is larger
  // than this part, in both directions (its luma's real size; as
  // PjCoro::smaller_by())
  int kp_by() const {
    int k = 0;
    while (k < 3 && (cur_rw[0] << (k + 1)) <= kp_rw[0] && (cur_rh[0] << (k + 1)) <= kp_rh[0]) k++;
    return k;
  }
  // the largest place of a crop across (d 0) or down (1), in iMCUs: of the
  // planes the least
  int kc_max(int d) const {
    int m = 1 << 30;
    for (int c = 0; c < npl; c++) {
      const int k = d ? (kp_h[c] - pl[c].h) / cur_uy[c] : (kp_w[c] - pl[c].w) / cur_ux[c];
      m = q_min(m, k);
    }
    return m;
  }
  // the kept planes cut to this part's size, from (ox, oy) iMCUs on
  void kc_apply(int ox, int oy) {
    for (int c = 0; c < kp_nc; c++) {
      const JPlane& p = pl[c];
      const sz x0 = (sz)ox * cur_ux[c], y0 = (sz)oy * cur_uy[c];
      short* o = (short*)mem_alloc((sz)p.w * p.h * 64 * sizeof(short));
      for (int y = 0; y < p.h; y++) memcpy(o + (sz)y * p.w * 64, kp[c] + ((y0 + y) * kp_w[c] + x0) * 64, (sz)p.w * 64 * sizeof(short));
      kp_drop(kp[c]);
      kp[c] = o;
      kp_w[c] = p.w, kp_h[c] = p.h, kp_rw[c] = cur_rw[c], kp_rh[c] = cur_rh[c];
      kp_cw[c] = q_min(kp_cw[c] - (int)x0, p.w), kp_ch[c] = q_min(kp_ch[c] - (int)y0, p.h);
    }
  }
  // compressing: of the transforms in mask, the one (t) whose kept luma
  // DCs (times their step) differ least from this part's, at the place
  // (ox, oy) where they differ least if this part is smaller (cr 1 if they
  // differ by under half the DC's step on average, a crop: else none); the
  // kept part as it is unless another halves that
  void kt_pick(int mask, int& tb, int& cb, int& xb, int& yb) const { kt_pick_of(kt_kept(), kt_cur(), mask, tb, cb, xb, yb); }
  // (of k's planes, u's)
  static void kt_pick_of(const KtPart& k, const KtPart& u, int mask, int& tb, int& cb, int& xb, int& yb) {
    const int pw = u.w[0], ph = u.h[0];
    const sz n = (sz)pw * ph;
    i32* a = (i32*)mem_alloc(n * sizeof(i32));
    for (sz i = 0; i < n; i++) a[i] = u.luma[i * 64] * u.q0;
    i64 s0 = -1, sb = -1;
    tb = cb = xb = yb = 0;
    for (int t = 0; t < 8; t++) {
      if (!(mask >> t & 1)) continue;
      const bool T = t & 1;
      const int W = T ? k.h[0] : k.w[0], H = T ? k.w[0] : k.h[0], cw = T ? k.ch[0] : k.cw[0], ch = T ? k.cw[0] : k.ch[0];
      i32* g = (i32*)mem_alloc((sz)W * H * sizeof(i32));
      for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) g[(sz)y * W + x] = k.luma[kt_src(t, x, y, W, H, cw, ch) * 64] * k.q0;
      // (the differences at a place, given up past lim)
      auto diff = [&](int x0, int y0, i64 lim) {
        i64 s = 0;
        for (int y = 0; y < ph && (lim < 0 || s <= lim); y++) {
          const i32 *r = a + (sz)y * pw, *kr = g + (sz)(y0 + y) * W + x0;
          for (int x = 0; x < pw; x++) s += r[x] > kr[x] ? r[x] - kr[x] : kr[x] - r[x];
        }
        return s;
      };
      if (W == pw && H == ph) {
        const i64 s = diff(0, 0, -1);
        if (!t) s0 = s;
        if (sb < 0 || s < sb) sb = s, tb = t, cb = 0, xb = yb = 0;
      } else {
        // (each place whose 16 blocks spread over the part agree within a
        // step each, then the differences over the part's)
        const int ux = u.ux[0], uy = u.uy[0];
        const int mx = q_min((W - pw) / ux, kc_max_of(k, u, t, 0)), my = q_min((H - ph) / uy, kc_max_of(k, u, t, 1));
        int px[16], py[16];
        for (int i = 0; i < 16; i++) px[i] = (int)((i64)(2 * (i & 3) + 1) * pw / 8), py[i] = (int)((i64)(2 * (i >> 2) + 1) * ph / 8);
        const i32 st = u.q0;
        for (int oy = 0; oy <= my; oy++)
          for (int ox = 0; ox <= mx; ox++) {
            const int x0 = ox * ux, y0 = oy * uy;
            int i = 0;
            for (; i < 16; i++) {
              const i32 d = a[(sz)py[i] * pw + px[i]] - g[(sz)(y0 + py[i]) * W + x0 + px[i]];
              if (d > st || d < -st) break;
            }
            if (i < 16) continue;
            const i64 s = diff(x0, y0, sb);
            if (s * 2 < (i64)n * st && (sb < 0 || s < sb)) sb = s, tb = t, cb = 1, xb = ox, yb = oy;
          }
      }
      mem_free(g);
    }
    mem_free(a);
    if (s0 >= 0 && tb && 2 * sb >= s0) tb = 0, cb = 0, xb = yb = 0;
    if (sb < 0) tb = __builtin_ctz((unsigned)mask), cb = xb = yb = 0;  // (no crop found: none)
  }
  // compressing (version 110's earlier images, PjCoro::ref_keep()):
  // whether k's planes, kept as coefficients, give u's (tmp_open()'s) their
  // size through a transform that fits (kt_fits_of(), kt_pick_of()'s: a
  // copy turned or mirrored), or a crop
  static bool kt_usable_of(const KtPart& k, const KtPart& u) {
    if (k.n != u.n) return false;
    int mask = 0;
    for (int t = 0; t < 8; t++)
      if (kt_fits_of(k, u, t)) mask |= 1 << t;
    if (!mask) return false;
    int t, cr, ox, oy;
    kt_pick_of(k, u, mask, t, cr, ox, oy);
    if (cr) return true;
    const bool T = t & 1;
    for (int c = 0; c < u.n; c++)
      if ((T ? k.h[c] : k.w[c]) != u.w[c] || (T ? k.w[c] : k.h[c]) != u.h[c]) return false;
    return true;
  }
  // the largest place of a crop of the kept part through transform t
  int kc_max_t(int t, int d) const { return kc_max_of(kt_kept(), kt_cur(), t, d); }
  static int kc_max_of(const KtPart& k, const KtPart& u, int t, int d) {
    const bool T = t & 1;
    int m = 1 << 30;
    for (int c = 0; c < u.n; c++) {
      const int e = (d ? (T ? k.w[c] : k.h[c]) - u.h[c] : (T ? k.h[c] : k.w[c]) - u.w[c]);
      m = q_min(m, e / (d ? u.uy[c] : u.ux[c]));
    }
    return m;
  }
  // the part just coded kept: mode 1 its planes as coded; 2 (version 9)
  // their pixels reduced 2^keep_s times (j_row_reduced())
  void tmp_keep(int mode) {
    for (int c = 0; c < kp_nc; c++) kp_drop(kp[c]);
    kp_nc = npl, kp_mode = mode, kp_s = keep_s;
    for (int c = 0; c < npl; c++) {
      const JPlane& p = pl[c];
      kp_w[c] = p.w, kp_h[c] = p.h, kp_sx[c] = p.sx, kp_sy[c] = p.sy;
      memcpy(kp_q[c], p.q, sizeof p.q);
      kp_rw[c] = cur_rw[c], kp_rh[c] = cur_rh[c];
      kp_ux[c] = cur_ux[c], kp_uy[c] = cur_uy[c], kp_cw[c] = cur_cw[c], kp_ch[c] = cur_ch[c];
      sz n = (sz)p.w * p.h * 64;
      if (mode == 1) {
        kp[c] = (short*)mem_alloc(n * sizeof(short));
        memcpy(kp[c], p.coef, n * sizeof(short));
        continue;
      }
      const int s = keep_s, rs = 8 >> s;
      kp_pw[c] = (p.w * 8) >> s, kp_ph[c] = (p.h * 8) >> s;
      i16* o = (i16*)mem_alloc((sz)kp_pw[c] * kp_ph[c] * sizeof(i16));
      for (int by = 0; by < p.h; by++) {
        i16* r = o + (sz)by * rs * kp_pw[c];
        if (s) j_row_reduced(p.coef + (sz)by * p.w * 64, p.q, p.w, s, r);
        else j_row_pixels(p.coef + (sz)by * p.w * 64, p.q, p.w, r);
      }
      kp[c] = (short*)o;
    }
  }

  // version 110: the kept part made an image's planes coef of ji (an
  // earlier image parsed again, PjCoro::ref_keep(): neither cut nor
  // shifted), as tmp_keep(mode) keeps a part coded in its own layout (mode
  // 2 its pixels reduced 2^s times)
  template <class JI>
  void kp_set(const JI& ji, short* const* coef, int mode, int s) {
    for (int c = 0; c < kp_nc; c++) kp_drop(kp[c]);
    kp_nc = ji.nc, kp_mode = mode, kp_s = mode == 2 ? s : 0, kp_tr = false;
    const bool one = ji.nc == 1;
    for (int c = 0; c < ji.nc; c++) {
      const int w = ji.pw[c], h = ji.ph[c];
      kp_w[c] = w, kp_h[c] = h;
      kp_sx[c] = ji.hs[0] / ji.hs[c] > 1 ? ji.hs[0] / ji.hs[c] : 1;
      kp_sy[c] = ji.vs[0] / ji.vs[c] > 1 ? ji.vs[0] / ji.vs[c] : 1;
      for (int k = 0; k < 64; k++) kp_q[c][k] = (ji.q[c][k] > 0 ? ji.q[c][k] : 1) << ji.sh[c][k];
      kp_rw[c] = ((i64)ji.X * ji.hs[c] + ji.maxh - 1) / ji.maxh;
      kp_rh[c] = ((i64)ji.Y * ji.vs[c] + ji.maxv - 1) / ji.maxv;
      kp_ux[c] = one ? 1 : ji.hs[c], kp_uy[c] = one ? 1 : ji.vs[c];
      kp_cw[c] = q_min(ji.X / (8 * (one ? 1 : ji.maxh)) * kp_ux[c], w);
      kp_ch[c] = q_min(ji.Y / (8 * (one ? 1 : ji.maxv)) * kp_uy[c], h);
      if (mode == 1) {
        const sz n = (sz)w * h * 64;
        kp[c] = (short*)mem_alloc(n * sizeof(short));
        memcpy(kp[c], coef[c], n * sizeof(short));
        continue;
      }
      const int rs = 8 >> kp_s;
      kp_pw[c] = (w * 8) >> kp_s, kp_ph[c] = (h * 8) >> kp_s;
      i16* o = (i16*)mem_alloc((sz)kp_pw[c] * kp_ph[c] * sizeof(i16));
      for (int by = 0; by < h; by++) {
        i16* r = o + (sz)by * rs * kp_pw[c];
        if (kp_s) j_row_reduced(coef[c] + (sz)by * w * 64, kp_q[c], w, kp_s, r);
        else j_row_pixels(coef[c] + (sz)by * w * 64, kp_q[c], w, r);
      }
      kp[c] = (short*)o;
    }
  }
  // compressing: whether the kept part is planes coef of ji as they are
  template <class JI>
  bool kp_is(const JI& ji, short* const* coef) const {
    if (kp_mode != 1 || kp_tr || kp_nc != ji.nc) return false;
    for (int c = 0; c < ji.nc; c++)
      if (kp_w[c] != ji.pw[c] || kp_h[c] != ji.ph[c] || memcmp(kp[c], coef[c], (sz)ji.pw[c] * ji.ph[c] * 64 * sizeof(short)))
        return false;
    return true;
  }

  // compressing: the kept part whose bottom row's pixels best continue
  // this part's first row (luma), if well enough, and whether the latest's
  // right column continues its first column
  void stitch_pick(bool any_a, bool any_l, int& da, int& dl) {
    const JPlane& p = pl[0];
    const int w = p.w, h = p.h;
    // the first and second rows of the first row's blocks, of the first
    // column's the first and second columns (x8, as JPlane::border)
    i32* r0 = (i32*)mem_alloc(((sz)w + h) * 16 * sizeof(i32));
    i32 *r1 = r0 + (sz)w * 8, *c0 = r1 + (sz)w * 8, *c1 = c0 + (sz)h * 8;
    i64 in_a = 0, in_l = 0;
    for (int i = 0; i < w + h; i++) {
      const bool row = i < w;
      const short* b = p.coef + (row ? (sz)i : (sz)(i - w) * w) * 64;
      i32 px[64];
      j_idct(b, p.q, px);
      const i32 d8 = (i32)b[0] * p.q[0];
      for (int k = 0; k < 8; k++) {
        i32 u = q_clamp<i32>((row ? px[k] : px[k * 8]) + d8, -32768, 32767);
        i32 v = q_clamp<i32>((row ? px[8 + k] : px[k * 8 + 1]) + d8, -32768, 32767);
        if (row) r0[i * 8 + k] = u, r1[i * 8 + k] = v, in_a += q_abs64((i64)u - v);
        else c0[(i - w) * 8 + k] = u, c1[(i - w) * 8 + k] = v, in_l += q_abs64((i64)u - v);
      }
    }
    if (any_a) {
      i64 best = -1;
      for (int d = 1; d <= edg_n; d++) {
        const JEdge& e = edge_rec(d);
        if (!edge_fits(e, true, false)) continue;
        i64 s = edge_diff(e.c[0].bs, w, 0, r0, best < 0 ? INT64_MAX : best);
        if (best < 0 || s < best) best = s, da = d;
      }
      if (best * 4 > in_a * ST_T + (i64)w * 8 * ST_E) da = 0;
    }
    if (any_l) {
      i64 s = edge_diff(edge_rec(1).c[0].rs, h, 16, c0, INT64_MAX);
      dl = s * 4 <= in_l * ST_T + (i64)h * 8 * ST_E;
    }
    mem_free(r0);
  }

  // Whether every value of each coefficient is a multiple of 2^sh (the
  // compressor's check before it codes them shifted: it holds by the way
  // progressive scans store values, for an image whose scans parsed)
  template <class JI>
  static bool planes_multiples(const JI& ji, short* const* coef) {
    for (int c = 0; c < ji.nc; c++) {
      short m[64];
      bool any = false;
      for (int k = 0; k < 64; k++) m[k] = (short)((1 << ji.sh[c][k]) - 1), any |= m[k] != 0;
      if (!any) continue;
      const short* p = coef[c];
      for (sz i = 0, n = (sz)ji.pw[c] * ji.ph[c]; i < n; i++, p += 64) {
        short o = 0;
        for (int k = 0; k < 64; k++) o |= (short)(p[k] & m[k]);
        if (o) return false;
      }
    }
    return true;
  }
  // the planes shifted right by sh (compressing, before they are coded) or
  // left (after: back, or the values decoded)
  template <class JI>
  static void planes_shift(const JI& ji, short** coef, bool left) {
    for (int c = 0; c < ji.nc; c++) {
      const u8* sh = ji.sh[c];
      short* p = coef[c];
      for (sz i = 0, n = (sz)ji.pw[c] * ji.ph[c]; i < n; i++, p += 64)
        for (int k = 0; k < 64; k++) p[k] = left ? (short)((i32)p[k] * (1 << sh[k])) : (short)(p[k] >> sh[k]);
    }
  }

  // the coefficients of a part: coded from the planes coef[] (ENC), or
  // decoded into them (zeros to start); shifted right by sh while coded
  template <class JI>
  void code_jpeg(const JI& ji, short** coef) {
    if (ENC && ji.shifted) planes_shift(ji, coef, false);
    int ref[4];
    short* pc[4] = {};
    for (int c = 0; c < ji.nc; c++) pc[c] = coef[c];
    planes_dif(ji, pc, ref);
    code_planes(ji, pc);
    const sz n = (sz)ji.pw[0] * ji.ph[0] * 64;
    for (int c = 1; c < ji.nc; c++)
      if (ref[c] >= 0) dif_add(pc[c], pc[ref[c]], n, 1);
    if (ji.shifted) planes_shift(ji, coef, true);
  }
  // version 100: a part's planes after the first coded as their differences
  // from an earlier plane's, as the compressor picks (an RGB or CMYK image's:
  // its components alike, as a YCbCr image's are not, whose chroma has steps
  // or sampling of its own). A plane may be one (dif_ok()) whose sampling,
  // steps (and shifts) and scans' reach are the first plane's, of an image
  // neither cut nor with gaps (whose blocks past the cut or the gaps are coded
  // as nothing, where a difference would not be); each such plane's
  // ctl(kCtlDif) the plane it is the difference from, 1 more, or 0. The values
  // wrapped to 16 bits (dif_add()), each plane is decoded, after all, from
  // those it takes (and the compressor's back after coding); its blocks'
  // contexts are the planes as coded (the chroma's luma and first chroma
  // planes those too: green less red, then blue less green, of 47 images 5.7 %
  // smaller, either alone 0.1 and 2.2 %). By the differences alone, of 96
  // RGB images (cjpeg -rgb, Kodak's at quality 50 to 95) 4.8 % smaller (2.2
  // to 8.5 %: 5.9 % at quality 50, 4.3 at 95), two TIFFs of RGB JPEG strips
  // 8.3 and 8.7 %, CMYK ones 1.2 to 4.2 %; of 478 files, 13 smaller by
  // 84,506 bytes, the others the same. (Each plane taking the plane before, or none: a SWOP CMYK
  // image's black from yellow, not magenta, 0.5 % larger; where dif_pick()'s
  // guess finds the difference cheaper at all, not by 10 %: a TIFF's strips
  // 0.4 % larger than before, against 0.6 % smaller.) Where every plane is
  // one, ctl(kCtlFirst) first names the plane coded first, the others after
  // it in their order (coef[] in that order), as the compressor picks
  // (first_pick()): of the 96 RGB images, green first 0.35 % smaller (85 of
  // them, up to 3.6 %; two 1.6 and 2.0 % larger), as first_pick() picks
  // 0.37 % (none more than 0.06 % larger), the better of each 0.43 %; blue
  // first about 1 % larger than red. Of 36 CMYK images (32 of Kodak's
  // through four press profiles by littleCMS), black first 1.0 % smaller
  // and the best first of each 1.5 %, but the corpus's A10 in CMYK 1.3 % and
  // a small one 2.7 % larger black first, and neither the guess nor the
  // nonzero values found the best: there the first stays first. With both,
  // the 96 RGB images 5.2 % smaller than before (2.9 to 9.1 %), of 478 files
  // 13 smaller by 85,538 bytes. (Weights other than 1 by quarters, green
  // less 3/4 or 5/4 of red: 2.2 and 2.5 % larger on 16 of the RGB images)
  template <class JI>
  static bool dif_ok(const JI& ji, int c) {
    return ji.hs[c] == ji.hs[0] && ji.vs[c] == ji.vs[0] && ji.pw[c] == ji.pw[0] && ji.ph[c] == ji.ph[0] && !memcmp(ji.q[c], ji.q[0], sizeof ji.q[0]) &&
           !memcmp(ji.sh[c], ji.sh[0], sizeof ji.sh[0]) && ji.dc_coded[c] == ji.dc_coded[0] && ji.ac_coded[c] == ji.ac_coded[0] && ji.dc_w(c) == ji.dc_w(0) &&
           ji.dc_h(c) == ji.dc_h(0) && ji.ac_w(c) == ji.ac_w(0) && ji.ac_h(c) == ji.ac_h(0) && !ji.gdead[c];
  }
  static void dif_add(short* d, const short* s, sz n, int sg) {
    for (sz i = 0; i < n; i++) d[i] = (short)(d[i] + sg * s[i]);
  }
  template <class JI>
  void planes_dif(const JI& ji, short** coef, int* ref) {
    for (int c = 0; c < 4; c++) ref[c] = -1;
    if (ji.nc < 2 || ji.cut || ji.lossless || ji.gdead[0] || !dif_ok(ji, 1)) return;
    const sz n = (sz)ji.pw[0] * ji.ph[0] * 64;
    bool all = true;
    for (int c = 2; c < ji.nc; c++) all = all && dif_ok(ji, c);
    if (all) {
      const i64 f = this->ctl(kCtlFirst, ENC ? first_pick(ji, coef) : 0);
      if (f < 0 || f >= ji.nc) err_raise("corrupt stream: a part's first plane %lld", (long long)f);
      short* t = coef[f];
      for (int c = (int)f; c > 0; c--) coef[c] = coef[c - 1];
      coef[0] = t;
    }
    for (int c = 1; c < ji.nc; c++) {
      if (!dif_ok(ji, c)) continue;
      const i64 t = this->ctl(kCtlDif, ENC ? dif_pick(ji, coef, c) + 1 : 0);
      if (t < 0 || t > c || (t > 1 && !dif_ok(ji, (int)t - 1))) err_raise("corrupt stream: a plane's reference %lld", (long long)t);
      ref[c] = (int)t - 1;
    }
    if (ENC)
      for (int c = ji.nc - 1; c > 0; c--)
        if (ref[c] >= 0) dif_add(coef[c], coef[ref[c]], n, -1);
  }
  // compressing: the plane coded first, of an image of three planes alike
  // the second (green) where its difference from the first is cheaper by
  // dif_pick()'s guess and it has at most 1/256 more nonzero values than the
  // first, else the first (as green first by the 96 images: a margin of 0
  // 0.34 % smaller, 1/100 0.39 %, but then the corpus's A10 in RGB larger
  // than before version 100; by the guess of bits, the plane cheaper by it
  // first, 0.36 %)
  template <class JI>
  int first_pick(const JI& ji, short** coef) {
    if (ji.nc != 3 || dif_pick(ji, coef, 1)) return 0;
    const sz n = (sz)ji.pw[0] * ji.ph[0] * 64;
    u64 a = 0, b = 0;
    for (sz i = 0; i < n; i++) a += coef[0][i] != 0, b += coef[1][i] != 0;
    return b * 256 < a * 257;
  }
  // compressing: the earlier plane whose difference from plane c is
  // cheapest by a guess of the bits (a nonzero value 2 floor(log2 abs(v)) +
  // 3, a zero none), and cheaper than c itself by a tenth; -1 none
  template <class JI>
  int dif_pick(const JI& ji, short** coef, int c) {
    const sz n = (sz)ji.pw[0] * ji.ph[0] * 64;
    auto lg = [](i32 v) -> u64 { return v ? 2 * (u64)(32 - __builtin_clz((u32)q_abs(v))) + 1 : 0; };
    u64 b = 0;
    int r = -1;
    for (sz i = 0; i < n; i++) b += lg(coef[c][i]);
    b -= b / 10;
    for (int k = 0; k < c; k++) {
      if (!dif_ok(ji, k)) continue;
      u64 m = 0;
      for (sz i = 0; i < n && m < b; i++) m += lg((i32)coef[c][i] - coef[k][i]);
      if (m < b) b = m, r = k;
    }
    return r;
  }
  // (version 135, the compressor's) whether a plane's edges are coded place
  // by place (code_block()): a luma plane of kEpMin blocks or more where
  // the zeros after an edge's last nonzero value, which the places code
  // and the count does not, are kEpZeros/2 an edge or fewer over its coded
  // blocks (both edges of each). Of 14 images coded with every plane's
  // edges place by place (version 130's coding), decompressing (-t 1) took
  // from 0.9 % less time to 0.8 % more on those of 2.2 such zeros an edge
  // or fewer in the luma (scanned pages, A10, a textured photograph at
  // quality 90), 3 to 4 % more at 3.1 and 3.3, 9 to 16 % more at 4.4 to 5.2
  // (large photographs, 0.2 to 1.0 % smaller). A smaller plane learns too
  // little of the places from ed's start (of 4,096 to 5,859 blocks 0.02 to
  // 0.19 % larger, a thumbnail's larger; of 13,625 and 15,552 0.02 %
  // smaller). A chroma plane (after version 135, the compressor's alone: a
  // decompressor of version 135 reads every plane's flag) where the luma
  // plane took it, of 4*kEpMin blocks or more, with kEpZerosC/2 such zeros
  // an edge or fewer: the 11 scanned pages of Ramin_Djawadi.tar (chroma
  // planes of 38,528 to 63,184 blocks, 1.6 to 5.3 such zeros) 0.14 %
  // smaller, decompressing them (-t 1) 0.2 to 2.3 % slower and with the
  // default threads within the noise (the luma's thread the longest); of
  // the 135 photographs and others of the test sets two changed, at 4:4:4
  // (bhimtal's Cb at 5.5 0.05 % smaller, coffee's at 2.2 and 1.7 95 bytes
  // larger). Sparser chroma did not gain (6.0 such zeros: the kingfisher's
  // 101 bytes larger, Disc.JPG's 20), nor A10's Cb of 15,552 blocks (334
  // bytes larger at 2.3); and without the luma's (large photographs) one
  // 0.1 % smaller decompressing 4 % slower (-t 1)
  static constexpr u64 kEpZeros = 5, kEpZerosC = 11, kEpMin = 8192;
  bool ep_pick(int c) const {
    const JPlane& P = pl[c];
    if (!P.ac_coded || (!P.luma && !epf_[0])) return false;
    const int w = q_min(P.w, P.ac_w), h = q_min(P.h, P.ac_h);
    if ((u64)w * (u64)h < (P.luma ? kEpMin : 4 * kEpMin)) return false;
    u64 z = 0, e = 0;
    for (int by = 0; by < h; by++)
      for (int bx = 0; bx < w; bx++) {
        const short* b = P.coef + ((sz)by * P.w + bx) * 64;
        int la = 0, ll = 0;
        for (int i = 1; i < 8; i++) la = b[i] ? i : la, ll = b[i * 8] ? i : ll;
        z += (u64)(14 - la - ll), e += 2;
      }
    return e && 2 * z <= (P.luma ? kEpZeros : kEpZerosC) * e;
  }
  // a plane of the part (code_planes()): coded by this state (version 77:
  // a split part's luma plane by this one, its chroma planes by cw_, each
  // row after the luma rows it reads, gate_)
  void code_plane(int prec, int c, int keep) {
    JPlane& P = pl[c];
    ep_cur_ = c < 4 && epf_[c];
    memset(P.dpt, 0, ((sz)P.w + 1) * 2 * sizeof *P.dpt);
    // (version 15) the archive's first plane of each index with kVtMin
    // blocks or more (version 16: and quantized finely, vfine()): its
    // first eighth of rows (kVtMax blocks at most) coded by ac, ed and dc,
    // which ah, eh and dh learn too (dry), the bits each would take
    // counted over the second half of those rows; then
    // each value family as the one of its two that took fewer, in this
    // plane and the later ones of its index (komla-jpeg -3's contexts,
    // finer, win on some images: a smooth photo at quality 99 4 % smaller;
    // a smaller plane, a thumbnail's, takes ac, ed and dc, whose coarser
    // contexts learn faster)
    // (version 17) a plane of a sequence's frame (one that takes the frame
    // before as context, and whose next one takes it: Motion JPEG's frames,
    // a burst's photographs, a DICOM file's), among the first kVsN of its
    // index: coded in its index's sets as last chosen (or ac, ed and dc),
    // which the other ones learn too (dry), the bits each would take
    // counted over the whole plane; then each value family as the one that
    // took fewer, in the sequence's next frames, of any size or
    // quantization (komla-jpeg -3's finer contexts learn slower: of a
    // clip, the frame first tried takes ac, ed and dc, and a later one
    // often the other: a clip of 30 frames 4.6 % smaller, a DICOM file of
    // 120 colour frames 1.7 %)
    const bool sq = keep == 1 && tcon_ && c < 4 && vsq_[c] < kVsN,
               big = (u64)P.w * (u64)P.h >= kVtMin && vfine(P, prec),
               known = c < 4 && vdec_[c][0] >= 0 && (big || (tcon_ && vsq_[c] > 0));
    vhon_ = c < 4 && vhf_[c];
    if (vhon_ && !vh_) vh_make();
    if (!vhon_) this->v_ac.hf = this->v_ah.hf = this->v_ed.hf = this->v_eh.hf = this->v_dc.hf = this->v_dh.hf = nullptr;
    int tr = big && !known && !sq && c < 4 ? (P.h + 7) / 8 : 0;
    if ((u64)tr * (u64)P.w > kVtMax) tr = (int)((kVtMax + (u64)P.w - 1) / (u64)P.w);
    if (tr == 1) tr = 2;
    mt_open(c);
    for (int k = 0; k < 3; k++) vs_[k] = known ? vdec_[c][k] : 0;
    // (version 85) a plane whose flag is on: ah, eh and dh from its first
    // row, no trial (code_planes())
    if (c < 4 && vof_[c]) {
      tr = 0;
      for (int k = 0; k < 3; k++) vs_[k] = 1;
      this->valt_map();
    }
    // (version 117) a trial's entry: compressing, made now and filled at
    // its end (vcp_); decompressing, read now (vcq_), its other sets run
    // only where they code later in this state, its choice as it says
    u32 ve = 0, vi = 0;
    const bool vrd = !ENC && vc117_ && tr;
    if (tr && ENC) vi = vc_push();
    if (vrd) {
      if (vci_ >= vcn_) err_raise("corrupt stream: a trial without its choice");
      ve = vcq_[vci_++];
      if (ve > 127 || (ve & 7 & ~(ve >> 4))) err_raise("corrupt stream: a trial's choice %u", ve);
    }
    vt_ = (u8)(sq ? 7 : !tr ? 0 : vrd ? ve >> 4 : 7);
    if (vt_) this->valt_map();
    for (int k = 0; k < 3; k++)
      if (vs_[k] || sq) this->vtake(k), vc_use(k);
    // (version 151) the values by closed forms; and, where no histogram,
    // match model or prefix counters (which only a plane with a match model
    // has) take the mixers' last four inputs, the edge values and the DCs
    // with their predictions in them
    zon_ = this->zx_v151_ && !vhon_ && !mth_;
    this->v_ac.forms(this->zx_v151_, false), this->v_ah.forms(this->zx_v151_, false);
    this->v_ed.forms(this->zx_v151_, zon_), this->v_eh.forms(this->zx_v151_, zon_);
    this->v_dc.forms(this->zx_v151_, zon_), this->v_dh.forms(this->zx_v151_, zon_);
    this->v_ac.dry = sq && vs_[0], this->v_ed.dry = sq && vs_[1], this->v_dc.dry = sq && vs_[2];
    this->v_ah.dry = (vt_ & 1) && !vs_[0], this->v_eh.dry = (vt_ & 2) && !vs_[1], this->v_dh.dry = (vt_ & 4) && !vs_[2];
    if (sq) vmeter(true);
    // (compressing) the decisions coded by a thread of their own, where one
    // is left (pp_start()), until the plane's end, the trial's counts read
    // after the decisions before them are coded (pp_drain())
    ErrTrap pt;
    u64 pgg = 0;  // (the progress line's: pg_guess())
    if (ENC && pg_) pgo_ = pg_out();
    const bool pp = pp_start(c);
    if (pp) {
      if (setjmp(pt.jb)) {
        pp_stop(true);
        if (pt.code != 1 && err_trap_) err_jump(*err_trap_, pt.code);
        err_raise_s(pt.why);
      }
      err_push(pt);
    }
    for (int by = 0; by < P.h; by++) {
      if (halt_ && __atomic_load_n(halt_, __ATOMIC_ACQUIRE)) err_raise("stopped");
      if (tr && by == tr / 2 && !vrd) {
        if (pp) pp_drain();
        vmeter(true);
      }
      if (tr && by == tr) {
        if (pp) pp_drain();
        bool kept;
        if (vrd) {
          for (int k = 0; k < 3; k++) vs_[k] = ve >> k & 1;
          kept = ve >> 3 & 1;
        } else {
          vs_[0] = vpick(this->v_ah.cost, this->v_ac.cost);
          vs_[1] = vpick(this->v_eh.cost, this->v_ed.cost);
          vs_[2] = vpick(this->v_dh.cost, this->v_dc.cost);
          // (kept unless nothing was metered: an image cut in the trial)
          kept = (this->v_ac.cost | this->v_ed.cost | this->v_dc.cost) != 0;
          if (ENC) vcp_[vi] = (u8)(vs_[0] | vs_[1] << 1 | vs_[2] << 2 | (int)kept << 3);
        }
        for (int k = 0; k < 3; k++)
          if (vs_[k]) this->vtake(k), vc_use(k);
        if (kept)
          for (int k = 0; k < 3; k++) vdec_[c][k] = (signed char)vs_[k];
        vmeter(false);
        vt_ = 0;
        this->v_ah.dry = this->v_eh.dry = this->v_dh.dry = false;
      }
      if (fs_v132_ && nblocks >= kFs132 && els[0].sdv == 1) {
        if (fs_v133_) {
          for (auto& f : els) f.sdv = 8, f.dec = fits_dec(1) - 1;
          for (auto& f : ls) f.sdv = 2, f.dec = fits_dec(0) - 1;
        } else
          for (auto& f : els) f.sdv = 4;
      }
      if (pp)
        pp_row(nblocks);
      else
        row_rates(nblocks);
      if (gate_ && c && !luma_wait(q_min<i64>(pl[0].h, (i64)(by + 1) * P.sy))) err_raise("stopped");
      if (cbg_ && c > 1 && !cbg_->wait(pl[1].h == P.h ? q_min<i64>(pl[1].h, by + 1) : pl[1].h)) err_raise("stopped");
      if (P.lside) P.side_put(P.ri(-1, by), P.lside[by]);
      if (P.prow) tmp_row(c, by);
      // (decompressing a plane neither cut nor with gaps, whose blocks are
      // all written: the row's pages made first, tc_made())
      if (!ENC && !P.cut_on && !P.gdead) tc_made(P.coef + (sz)by * (sz)P.w * 64, (sz)P.w * 64 * sizeof *P.coef);
      for (int bx = 0; bx < P.w; bx++) {
        mt_pre(c, bx, by), code_block(c, bx, by), mt_post(c, bx, by);
        if (pp) pr_.give_some();
      }
      if (P.rsv && P.w) P.side_get(P.ri(P.w - 1, by), P.rsv[by]);
      nblocks += (u64)P.w;
      if (pg_) {
        if (ENC && !(by % kPgRow)) pgg = pg_guess(P, by);
        pg_row((u64)P.w, pgg);
      }
      if (gate_ && !c) gate_->raise(by + 1);
      if (crt_on_ && c == 1) crg_.raise(by + 1);
    }
    if (pp) err_pop(pt), pp_stop(false);
    if (ENC && pg_) pg_row(0, 0);
    mt_close();
    if (sq) {
      if (this->v_ac.cost | this->v_ed.cost | this->v_dc.cost | this->v_ah.cost | this->v_eh.cost | this->v_dh.cost) {
        vdec_[c][0] = (signed char)vpick(this->v_ah.cost, this->v_ac.cost);
        vdec_[c][1] = (signed char)vpick(this->v_eh.cost, this->v_ed.cost);
        vdec_[c][2] = (signed char)vpick(this->v_dh.cost, this->v_dc.cost);
      }
      vsq_[c]++;
      vmeter(false);
      vt_ = 0;
      this->v_ac.dry = this->v_ed.dry = this->v_dc.dry = false;
      this->v_ah.dry = this->v_eh.dry = this->v_dh.dry = false;
    }
  }
  template <class JI>
  void code_planes(const JI& ji, short** coef) {
    planes_open(ji, coef);
    if (ji.stitch) {
      for (int c = 0; c < npl; c++) pl[c].rsv = (JSide*)mem_alloc((sz)pl[c].h * sizeof(JSide));
      stitch_open();
    }
    tcon_ = false;
    const int keep = tmp_open(ji);
    // version 65: where the part takes the kept part's blocks as they are
    // (not moved, its quantization, through no curve; turned or cut to its
    // frame or not), ctl(kCtlSame) 1 if its coefficients are those exactly
    // (an image again, a still frame of footage, a copy whose metadata
    // alone changed, jpegtran's copy turned or cut), and they are copied
    // (its edges are then not kept for a later part to continue: they hold
    // what coding learnt)
    bool same = false;
    if (tcon_ && !sc_on && !mv_dx && !mv_dy && tm_sq && !tn_on && !lm_on && !ji.cut && kp_mode == 1 && kp_nc == npl) {
      bool eq = ENC;
      for (int c = 0; c < npl && eq; c++) eq = !memcmp(pl[c].coef, kp[c], (sz)pl[c].w * pl[c].h * 64 * sizeof(short));
      const i64 t = this->ctl(kCtlSame, eq);
      if (t < 0 || t > 1) err_raise("corrupt stream: a part's copy flag %lld", (long long)t);
      same = t;
      for (int c = 0; c < npl && same; c++) {
        if (!ENC) memcpy(pl[c].coef, kp[c], (sz)pl[c].w * pl[c].h * 64 * sizeof(short));
        nblocks += (u64)pl[c].w * pl[c].h;
      }
    }
    // version 83: each plane's flag (kCtlVh), whether its values take the
    // exact values' histograms (vh_). The compressor's: a plane whose values
    // show an earlier quantization's lattice (vh_score() kVhLattice or more,
    // of kVhMinN nonzero values or more), or one of a part whose steps are
    // the component's in the part before (the frames of a clip or a DICOM
    // file, a TIFF's tiles: the histograms learn each place's values over
    // the frames; on alone, a DICOM file of 120 colour frames 0.82 %
    // smaller). (Every plane's on: of 208 files, 0.006 % smaller than so,
    // and 2.3 % more instructions decompressing where they are off; of
    // those it leaves off, from 0.18 % smaller, photographs saved again at
    // quality 93 whose lattice the score misses, to 0.008 % larger.) Or one
    // where a place shows it (vh_score()'s K; compressor only, after
    // version 84: of 208 files, 10 smaller by 3,425 bytes, none larger;
    // every plane's on, 99 smaller by 7,342 and 52 larger by 1,453)
    PlScores sc;
    if (ENC && !same) sc.make(pl, npl);
    for (int c = 0; c < 4; c++) {
      vhf_[c] = false;
      if (c < npl && !same) {
        i64 v = 0;
        if (ENC) {
          const i64 n = sc.n[2 * c], s = sc.s[2 * c];
          const int k = sc.k[2 * c];
          v = (n >= kVhMinN && (s >= kVhLattice || k > 0)) || (vlr_ >> c & 1 && !memcmp(vlq_[c], pl[c].q, sizeof vlq_[c]));
          memcpy(vlq_[c], pl[c].q, sizeof vlq_[c]), vlr_ |= (u8)(1 << c);
        }
        const i64 t = this->ctl(kCtlVh, v);
        if (t < 0 || t > 1) err_raise("corrupt stream: a plane's histogram flag %lld", (long long)t);
        vhf_[c] = t;
      }
    }
    // version 85: each plane's flag (kCtlVo), whether its values take ah,
    // eh and dh, komla-jpeg -3's finer contexts, from its first row, with
    // no trial (code_plane()). The compressor's: a plane of kVoMinN blocks
    // of kVoNz nonzero AC values or more, of which kVoShare thousandths or
    // more are one before them again (vo_share()). The trial picks ac, ed
    // and dc for such a plane (its first rows, few glyphs yet, often show
    // none again, and the finer contexts learn slower), but they learn what
    // is drawn again: a screenshot of text at quality 75 14 % smaller, a
    // terminal's at 4:4:4 5.1 %, a chart 8.7 %, mma.jpg 0.14 %; the other
    // planes of 478 files the same within 3 bytes. (On for a share of 100
    // thousandths: mma.jpg's chroma too, 220 bytes fewer, but a screenshot
    // of code, 136, 0.7 % larger. Every plane's on: of the 478 files, 0.38 %
    // larger, small images to 7.7 %. On for 250 thousandths of the blocks
    // of one nonzero AC value or more: a smooth grey ramp 0.26 % larger, a
    // raw file's previews 3.9 KB.)
    // version 86: then each plane's flag (kCtlVm), whether its blocks take
    // the match model (mt_open()). The compressor's: a plane of kVoMinN
    // blocks of kVoNz nonzero AC values or more, of which a thousandth or
    // more are one before them again (a share of 1, vo_share()). A
    // screenshot of text at quality 75 62 % smaller, of code 9.4 %, a web
    // page's 5.7 %, a terminal's at 4:4:4 39 %, a chart 29 %; of 478 files,
    // 30 smaller by 333,666 bytes (mma.jpg 18 %, a DICOM file's 3D colour
    // frames 0.40 %, a photograph of sea and clouds 0.65 %, a Motion JPEG
    // clip 0.66 %) and 63 larger by 77 bytes, 4 at most. (Every plane's on:
    // photographs to 0.5 % larger, some smaller. No count flags: the text
    // 6.4 % larger, mma.jpg 2.8 %, the DICOM file's 0.08 % smaller; each
    // coded wherever there is a candidate: the text 1.0 % smaller, mma.jpg
    // 2.4 % and the DICOM file's 0.76 % larger; coded where its context's
    // flags have been the candidate's 3/5 of the time or more, the text
    // 1.1 % smaller, mma.jpg 0.39 % and the DICOM file's 0.05 % larger than
    // at 4/5; at 4/5 but where the candidate's count is 0 too, mma.jpg
    // 0.18 % smaller, the text 0.13 % and the DICOM file's 0.29 % larger)
    i64 vs[4] = {}, vn[4] = {};
    for (int c = 0; c < 4; c++) {
      vof_[c] = false;
      if (c < npl && !same) {
        i64 v = 0;
        if (ENC) {
          vs[c] = sc.s[2 * c + 1], vn[c] = sc.n[2 * c + 1];
          v = vn[c] >= kVoMinN && vs[c] >= kVoShare;
        }
        const i64 t = this->ctl(kCtlVo, v);
        if (t < 0 || t > 1) err_raise("corrupt stream: a plane's context set flag %lld", (long long)t);
        vof_[c] = t;
      }
    }
    // version 140: the flag 2 where the plane is shallow, its prefixes
    // looked for and put up to kMtDeep symbols alone (mt_sym(), mt_post()).
    // The compressor's: a plane of fewer than kVmDeep thousandths (a
    // photograph's). A photograph's blocks' longer prefixes are new: of
    // the 5.0 million prefixes a 3840x2160 photograph of sea and clouds
    // looks for, 69 % are past the 16th symbol and 0.05 % of those are
    // found; each costs a miss in a table of megabytes. It decompresses on
    // four CPUs in 4.88 s instead of 5.45 (with -t 1 8.95 instead of 9.67),
    // 0.020 % larger. A plane drawn again looks further: mma.jpg's (128 to
    // 317 thousandths) 4.3 % larger up to 16 alone, 1.6 % up to 24, 0.5 %
    // up to 32
    for (int c = 0; c < 4; c++) {
      vmf_[c] = mtsh_[c] = false;
      if (c < npl && !same) {
        const i64 v = ENC && vn[c] >= kVoMinN && vs[c] >= kVmShare ? (mt_v140_ && vs[c] < kVmDeep ? 2 : 1) : 0;
        const i64 t = this->ctl(kCtlVm, v);
        if (t < 0 || t > (mt_v140_ ? 2 : 1)) err_raise("corrupt stream: a plane's match flag %lld", (long long)t);
        vmf_[c] = t != 0, mtsh_[c] = t == 2;
      }
    }
    vm0_ = vs[0];
    // version 88: then, of each plane that takes the match model, the flag
    // (kCtlVi) whether its blocks take offsets (mt_ibc()): 0, 1, or the
    // plane's text lines' pitch in 1/16 pixel (128 to 1024), and where it is
    // not 0 its characters' pitch (kCtlVx: 0, or 96 to 512); the
    // compressor's by mt_itrial(). Of eight images drawn at whole pixels,
    // text 14 and 17 % smaller, a terminal's 16 to 23 %, code 17 %, a chart
    // 0.2 and 0.7 %; screenshots of web pages 9 and 10 %; photographs and
    // the 478 files the same within 5 bytes (the flags). The compressor
    // 1.3 times as slow on the text, 2.4 times on code (the search), the
    // decompressor as fast.
    for (int c = 0; c < 4; c++) {
      mtif_[c] = mtix_[c] = 0;
      if (c < npl && vmf_[c]) {
        int tx = 0;
        const i64 t = this->ctl(kCtlVi, ENC ? mt_itrial(c, tx) : 0);
        if (t < 0 || (t > 1 && t < 128) || t > 1024) err_raise("corrupt stream: a plane's offsets flag %lld", (long long)t);
        mtif_[c] = (int)t;
        if (t) {
          const i64 u = this->ctl(kCtlVx, tx);
          if (u != 0 && (u < 96 || u > 512)) err_raise("corrupt stream: a plane's characters' pitch %lld", (long long)u);
          mtix_[c] = (int)u;
        }
      }
    }
    // version 103: then, of each plane that takes the kept part's blocks
    // (P.prev; moved or not, but not resampled, sc_on), the flag (kCtlKb)
    // whether its blocks take the flag whether each is the kept block
    // (kb_flag()); the compressor's by kb_pick(). (Not in an archive of
    // version 100 to 102, kb_v103_)
    for (int c = 0; c < 4; c++) {
      kbf_[c] = false;
      if (c < npl && !same && pl[c].prev && !sc_on && kb_v103_) {
        const i64 t = this->ctl(kCtlKb, ENC && kb_pick(c));
        if (t < 0 || t > 1) err_raise("corrupt stream: a plane's kept blocks' flag %lld", (long long)t);
        kbf_[c] = t;
      }
    }
    // version 135: then each plane's flag (kCtlEp) whether its edges are
    // coded place by place (code_block()); the compressor's by ep_pick(),
    // a chroma plane's after the luma's
    for (int c = 0; c < 4; c++) {
      epf_[c] = false;
      if (c < npl && !same && ep_v135_) {
        const i64 t = this->ctl(kCtlEp, ENC && ep_pick(c));
        if (t < 0 || t > 1) err_raise("corrupt stream: a plane's edge places flag %lld", (long long)t);
        epf_[c] = t;
      }
    }
    // (version 91) a part whose luma takes offsets and a chroma plane of
    // its size too (4:4:4): the luma's offsets kept for its chroma planes
    // (mt_ibc(): their blocks' flag whether they take an offset by whether
    // the luma's took one, and where it did, whether it is the luma's).
    // A screenshot of code in colour at 4:4:4, quality 75, 2.5 % smaller,
    // 90 1.6 %; images whose chroma takes no offsets the same
    mt_lfree();
    mtcc_ = 0;
    for (int c = 1; c < npl && !same && mtif_[0] && !mtcc_; c++)
      if (mtif_[c] && pl[c].w == pl[0].w && pl[c].h == pl[0].h) mtcc_ = c;
    if (mtcc_) {
      const sz nb = (sz)pl[0].w * (sz)pl[0].h;
      mtlu_ = (u8*)calloc(nb ? nb : 1, 1), mtlo_ = (i16*)calloc(nb ? nb * 2 : 1, sizeof(i16));
      if (!mtlu_ || !mtlo_) err_raise("out of memory: the luma's offsets");
      mtru_ = mtlu_, mtro_ = mtlo_;
    }
    // (version 77) a part of more than one plane whose chroma planes have
    // kSplitMin blocks or more: its luma coded by this state and its chroma
    // by another, in a thread of their own (split_planes()); but not one
    // that takes the kept part's blocks as context (tcon_), whose chroma
    // learns from its luma how well the kept blocks predict (a cut copy of
    // a 1 MP 4:4:4 photograph after it: its Cb by the chroma state 75 %
    // more; the photograph and seven encodings of it, four of which take
    // the one before so, that copy among them, 0.40 % larger: PLAN.md
    // section 16): then coded by this state alone, its tables the whole
    // part's. (Version 128) unless it takes them moved (mv_dx, mv_dy, or
    // tile by tile, lm_on), a frame of a sequence or a burst, where the
    // split costs little (12 frames of 3000x2000 0.09 % more, 16 frames of
    // 1920x1080 0.05 % less; those seven encodings, none moved, as before)
    // and their decompression takes 12 to 23 % less time
    if (split_ && tcon_ && !(mo_v128_ && (mv_dx || mv_dy || lm_on))) split_ = false, fits_prev = img_total_, state_caps(img_total_, 0);
    // (version 136: a split part's luma alone in bands, split_planes();
    // version 137: a gray part's too)
    int br[4];
    const bool bd = !same && band_rows(ji, br);
    const bool lb = bd && lb_v136_ && (split_ || (lb_v137_ && npl == 1));
    if (bd && !lb)
      band_planes(ji.prec, keep, br);
    else if (lb || (split_ && !same))
      split_planes(ji.prec, keep, lb ? (npl > 1 ? ji.vs[0] : 1) : 0);
    else {
      pg_own_ = true;
      for (int c = 0; c < npl && !same; c++) code_plane(ji.prec, c, keep);
      pg_own_ = false;
    }
    planes_end();
    if (ji.stitch && !same) edge_push(npl && pl[0].lft);
    if (keep) tmp_keep(keep);
    tmp_close();
    planes_close();
  }
  // (version 77) a split part's planes: the luma by this state, through
  // lrc_, the chroma by cw_ (its own families, fits, errors and trials),
  // through its own coder, in a thread (none left of thr_free's, as with
  // -t 1, or none could be made: after the luma), each row of blocks after
  // the luma rows it reads (gate_). The two coders' streams are in memory,
  // and in the run's: each one's length (5 bytes as they are), then each
  // one's bytes, compressing after both are coded, decompressing read
  // before either is. Compressing, an 8 MP 4:4:4 photograph at quality 99
  // took 9.9 s instead of 12.2 (its Cr plane, after Cb, coded alone), a
  // 1 MP one 0.96 instead of 1.39, a 12.6 MP 4:2:0 one 2.3 instead of 2.7;
  // 1 and 2 MP 4:2:0 ones 7 to 17 % faster, their archives up to 0.07 %
  // larger (56 photographs: those of 16384 chroma blocks or more split
  // 0.007 % larger, 8192 0.009 %). (Cb's and Cr's rows in turn, each after
  // the luma rows it reads, took 7.6 s for the first, but 0.13 % more of
  // the 56: the chroma contexts are both planes', and learn Cr best after
  // all of Cb.)
  // (version 138) with -b, a part split from kSplitMinB chroma blocks (a
  // 0.5 MP 4:2:0 photograph's), its luma banded from kBandMinB blocks
  // (band_rows()): 47 photographs of 1.5 to 4 MP decompress 1.5 to 2.3
  // times as fast on four CPUs as without -b (a 2.5 MP 4:2:0 one in 0.57 s
  // instead of 1.21, a gray one in 0.23 s instead of 0.53; 4:4:4 ones less,
  // 1.15 times), their archives 0.44 % larger (one band below the first
  // 0.19 %, two 0.32 %; 2^14 blocks: 43 smaller images up to 3 % larger)
  static const u64 kSplitMin = 8192, kSplitMinB = 2048;
  u64 split_min() const { return bands_ && lb_v138_ ? kSplitMinB : kSplitMin; }
  void split_planes(int prec, int keep, int bv = 0) {
    // (version 137) a gray part's luma in bands too: no chroma states
    const bool ch = npl > 1;
    if (ch && !cw_) cw_new();
    if (!lrc_) lrc_ = (tc_rc<f_DEC>*)tc_map(sizeof(tc_rc<f_DEC>), "the luma's coder");
    // (version 125) its planes after the first chroma by the third state,
    // where they reached half kSplitMin blocks or more (all, but a cut
    // image's)
    const bool c3 = ch && cr_v125_ && npl > 2 && img_total_ - img_luma_ - img_cb_ >= split_min() / 2;
    if (c3 && !cr_) cr_new();
    JModel* const R = c3 ? cr_ : nullptr;
    // (version 136) a part that band_rows() takes (bv its luma's rows of
    // an MCU): the luma's rows from lr[0] by the second band's state, lr
    // from a byte k, the compressor's (lb_pick()): 0 no band, else the
    // band's first MCU row k/64 of the rows down; (version 137) up to four
    // bands, the rows from lr[i] by a state of their own (lb_state()), m
    // (0 to 3) of them, then their bytes k. Decompressing, read first (the
    // compressor writes them before the streams' lengths)
    int lr[kLbMax3], lk[kLbMax3], nb = 0;
    if (bv) {
      const int rows = pl[0].h / bv;
      if (ENC)
        nb = lb_pick(bv, lk);
      else if (lb_v137_) {
        nb = (int)this->plain_byte(0);
        if (nb > kLbMax3) err_raise("corrupt stream: a part in %d bands", nb + 1);
        for (int i = 0; i < nb; i++) lk[i] = (int)this->plain_byte(0);
      } else {
        lk[0] = (int)this->plain_byte(0);
        nb = lk[0] != 0;
      }
      // (each band's first row after the one before, within the plane, as
      // lb_pick() takes them)
      for (int i = 0; i < nb; i++) {
        const int r = rows * lk[i] / 64;
        if (lk[i] < kLbMin || lk[i] > kLbMax || (i && lk[i] < lk[i - 1] + kLbMin) || r < 1 || r >= rows || (i && r * bv <= lr[i - 1])) err_raise("corrupt stream: a band's row %d/64", lk[i]);
        lr[i] = r * bv;
      }
    }
    JModel* B[kLbMax3];
    for (int i = 0; i < nb; i++) {
      B[i] = lb_state(i);
      if (!B[i]->lrc_) B[i]->lrc_ = (tc_rc<f_DEC>*)tc_map(sizeof(tc_rc<f_DEC>), "the luma's coder");
    }
    int ns = 0;
    tc_rc<f_DEC>* rs[3 + kLbMax3];
    const char* name[3 + kLbMax3];
    static const char* const kLbName[kLbMax3] = {"lower luma", "third luma band", "fourth luma band"};
    rs[ns] = lrc_, name[ns++] = "luma";
    if (ch) rs[ns] = cw_, name[ns++] = "chroma";
    if (R) rs[ns] = R, name[ns++] = "Cr";
    for (int i = 0; i < nb; i++) rs[ns] = B[i]->lrc_, name[ns++] = kLbName[i];
    u8* volatile sb[3 + kLbMax3] = {};  // (set after the setjmp)
    const JPlane full = pl[0];  // (the luma's, whose rows from lr[0] the bands')
    volatile bool bon[kLbMax3] = {}, bgate[kLbMax3] = {};  // (each band's thread runs; its gate is open)
    volatile int bset = 0;  // (the bands set up)
    ErrTrap t;
    if (setjmp(t.jb)) {
      // an error (the streams cut short, the luma's): the chroma's thread
      // stopped (and the lower bands'), the part's planes the run's alone
      // again, then the error on
      const bool g = gate_ != nullptr;
      if (nb) __atomic_store_n(&bhalt_, 1, __ATOMIC_RELEASE);
      for (int i = 0; i < nb; i++)
        if (bgate[i]) B[i]->gs_.halt();
      cw_stop();
      if (g) gs_.close();
      for (int i = 0; i < nb; i++)
        if (bon[i]) B[i]->bthr_.join();
      gate_ = nullptr;
      if (ch) cw_->gate_ = nullptr, cw_->lbn_ = 0, cw_->cw_crt_ = 0;
      this->rewire(this);
      if (ch) cw_->img_clear(), cw_->crs_ = nullptr;
      if (R) R->img_clear();
      for (int i = 0; i < nb; i++) {
        if (bgate[i]) B[i]->gs_.close();
        B[i]->gate_ = nullptr, B[i]->rewire(B[i]);
        if (i < bset) band_unside(B[i]->pl[0]), B[i]->img_clear();
        B[i]->halt_ = nullptr, B[i]->lb_next_ = nullptr;
      }
      pl[0] = full;
      for (int i = 0; i < ns; i++) mem_free(sb[i]), mem_free(rs[i]->mem_take());
      if (t.code != 1 && err_trap_) err_jump(*err_trap_, t.code);
      err_raise_s(t.why);
    }
    err_push(t);
    if (ch) {
      cw_->state_open(R ? img_cb_ : img_total_ - img_luma_, img_total_);
      cw_->img_from(*this);
      cw_->cw_prec_ = prec, cw_->cw_keep_ = keep, cw_->cw_err_ = 0, cw_->crs_ = R;
    }
    if (R) {
      R->state_open(img_total_ - img_luma_ - img_cb_, img_total_);
      R->img_from(*this);
      R->cw_prec_ = prec, R->cw_keep_ = keep, R->cw_err_ = 0, R->crs_ = nullptr;
    }
    for (int i = 0; i < nb; i++) {
      // (the chroma states' luma the whole plane, taken above; this state's
      // its rows before lr[0], each band's its rows from lr[i] to the next
      // band's, with side information of their own, zeroed: its first row
      // none above it)
      const int r0 = lr[i], r1 = i + 1 < nb ? lr[i + 1] : full.h;
      JModel* const b = B[i];
      b->img_from(*this);
      JPlane& p = b->pl[0];
      p.border = nullptr, p.dcres = nullptr, p.eerr = nullptr, p.mask = nullptr, p.act = nullptr, p.cfl = nullptr, p.lerr = nullptr;
      p.dpx = nullptr, p.dpt = nullptr;
      p.coef = full.coef + (sz)r0 * (sz)p.w * 64, p.nz77 = full.nz77 + (sz)r0 * (sz)p.w;
      p.h = r1 - r0;
      p.dc_h = q_max(q_min(full.dc_h - r0, p.h), 0), p.ac_h = q_max(q_min(full.ac_h - r0, p.h), 0);
      if (p.rsv) p.rsv += r0;
      band_side(p);
      bset = i + 1;
      b->img_total_ = b->img_luma_ = (u64)p.w * (u64)p.h, b->img_cb_ = 0, b->split_ = false;
      b->state_open(b->img_luma_, img_total_);
      b->bw_prec_ = prec, b->bw_keep_ = keep, b->bw_err_ = 0;
    }
    if (nb) {
      JPlane& q = pl[0];
      q.h = lr[0], q.dc_h = q_min(q.dc_h, lr[0]), q.ac_h = q_min(q.ac_h, lr[0]);
    }
    if (!ENC) {
      const u64 pb = this->n_in;  // (the progress line's: the streams' bytes the part's span)
      u64 n[3 + kLbMax3];
      for (int i = 0; i < ns; i++) {
        n[i] = 0;
        for (int k = 0; k < 5; k++) n[i] = n[i] << 8 | this->plain_byte(0);
      }
      // (read as it comes: a damaged length cannot ask for more memory than
      // the bytes there are)
      for (int i = 0; i < ns; i++) {
        sz room = 0;
        for (u64 k = 0; k < n[i];) {
          if (k == room) {
            room = room ? 2 * room : 1 << 16;
            sb[i] = (u8*)mem_realloc(sb[i], room);
          }
          const sz m = (sz)(q_min<u64>(n[i], room) - k);
          this->rc_Bytes(sb[i] + k, m);  // (rc_Byte()'s, four at a time)
          k += m;
        }
      }
      for (int i = 0; i < ns; i++) rs[i]->mem_open(sb[i], (sz)n[i]);
      if (pg_) pg_->widen(pb, this->n_in - pb);
    } else
      for (int i = 0; i < ns; i++) rs[i]->mem_open(nullptr, 0);
    for (int i = 0; i < ns; i++) {
      const bool v = this->tc_verbose;
      rs[i]->Init();
      rs[i]->tc_verbose = v;
      rs[i]->rc_Init();
    }
    this->rewire(lrc_);
    for (int i = 0; i < nb; i++) B[i]->rewire(B[i]->lrc_);
    // the chroma's thread, then (version 136) the lower bands', the chroma
    // waiting on each band's gate. (Version 137) The run's places (thr.inc)
    // the bands' first, the chroma's threads beside them where the bands
    // took one (they mostly wait on the luma's rows); with fewer places
    // than bands, the bands in groups, each group's one after another in a
    // thread (this state's rows' group in this one), of rows as even as can
    // be (lb_groups())
    thr_on_ = false;
    if (ch) {
      gs_.open();
      gate_ = cw_->gate_ = &gs_;
    }
    if (nb) __atomic_store_n(&bhalt_, 0, __ATOMIC_RELEASE);
    for (int i = 0; i < nb; i++) {
      B[i]->halt_ = &bhalt_;
      B[i]->gs_.open(), B[i]->gate_ = &B[i]->gs_;
      bgate[i] = true;
      if (ch) cw_->lbg_[i] = &B[i]->gs_, cw_->lbr_[i] = lr[i];
    }
    // (the chroma's threads beside the run's places where the bands took
    // one, else as without bands: with three places, Cb's and Cr's taken
    // first, big_420 1.74 s, the bands' first and the chroma's beside them
    // 1.19 s on three CPUs, with two 2.41 and 1.56 on two)
    int tk = 0;  // (the places taken for the bands' threads)
    while (tk < nb && thr_take()) tk++;
    if (ch) {
      cw_->lbn_ = nb;
      cw_->cw_crt_ = tk > 0;
      thr_on_ = thr_.start(cw_run, cw_, (sz)8 << 20, !tk);  // (as the main thread's: Makefile)
      if (!thr_on_) gate_ = cw_->gate_ = nullptr, cw_->lbn_ = 0, gs_.close();
    }
    int head[kLbMax3 + 2];  // (each group's first band: 0 this state's rows, i + 1 B[i]'s)
    const int ng = lb_groups(lr, nb, full.h, tk + 1, head);
    for (int i = ng - 1; i < tk; i++) thr_give();
    for (int g = 0; g < ng; g++)
      for (int u = q_max(head[g], 1); u < head[g + 1]; u++) B[u - 1]->lb_next_ = u + 1 < head[g + 1] ? B[u] : nullptr;
    for (int g = 1; g < ng; g++) bon[head[g] - 1] = B[head[g] - 1]->bthr_.start(lb_run, B[head[g] - 1], (sz)8 << 20, false, true);
    code_plane(prec, 0, keep);
    // (this state's group's bands here, then those of a group whose thread
    // is not on, in order, before the chroma's rows that read them; the
    // chroma here, without gates, after all of them)
    if (head[1] > 1) lb_run(B[0]);
    for (int g = 1; g < ng; g++)
      if (!bon[head[g] - 1]) lb_run(B[head[g] - 1]);
    if (!thr_on_)
      for (int i = 0; i < nb; i++)
        if (bon[i]) {
          B[i]->bthr_.join();
          bon[i] = false;
        }
    err_pop(t);
    if (ch) {
      if (thr_on_) {
        thr_.join();
        thr_on_ = false;
      } else
        cw_run(cw_);
    }
    for (int i = 0; i < nb; i++)
      if (bon[i]) {
        B[i]->bthr_.join();
        bon[i] = false;
      }
    if (gate_) gs_.close();
    gate_ = nullptr;
    this->rewire(this);
    const char* why = nullptr;
    if (ch) {
      cw_->gate_ = nullptr, cw_->lbn_ = 0, cw_->cw_crt_ = 0;
      for (int c = 1; c < npl; c++) pl[c] = cw_->pl[c];
      cw_->img_clear(), cw_->crs_ = nullptr;
      if (R) R->img_clear();
      why = cw_->cw_err_ ? cw_->cw_why_ : nullptr;
    }
    // (a lower band's error first: the chroma stopped by it says only so)
    pl[0] = full;
    for (int i = nb - 1; i >= 0; i--) {
      JModel* const b = B[i];
      b->gs_.close(), b->gate_ = nullptr, b->rewire(b);
      bgate[i] = false;
      // (the part's last row's side information, the last band's, where
      // edge_push() reads it)
      JPlane& p = b->pl[0];
      JSide e;
      if (i == nb - 1 && p.h)
        for (int bx = 0; bx < p.w; bx++) p.side_get(p.ri(bx, p.h - 1), e), pl[0].side_put(pl[0].ri(bx, pl[0].h - 1), e);
      band_unside(p);
      b->img_clear(), b->halt_ = nullptr, b->lb_next_ = nullptr;
      if (b->bw_err_) why = b->bw_why_;
    }
    bset = 0;
    if (why) {
      for (int i = 0; i < ns; i++) mem_free(sb[i]), mem_free(rs[i]->mem_take());
      err_raise_s(why);
    }
    if (ENC) {
      sz n[3 + kLbMax3];
      for (int i = 0; i < ns; i++) rs[i]->rc_Quit(), n[i] = rs[i]->mem_len();
      if (bv && lb_v137_) {
        this->plain_byte((u32)nb);
        for (int i = 0; i < nb; i++) this->plain_byte((u32)lk[i]);
      } else if (bv)
        this->plain_byte((u32)(nb ? lk[0] : 0));
      for (int i = 0; i < ns; i++)
        for (int k = 4; k >= 0; k--) this->plain_byte((u32)((u64)n[i] >> (8 * k) & 255));
      for (int i = 0; i < ns; i++) {
        const u8* p = rs[i]->mem_b;
        for (sz k = 0; k < n[i]; k++) this->rc_Byte(p[k]);
        mem_free(rs[i]->mem_take());
      }
    } else {
      // (each stream's every byte read: no more, as the run's)
      for (int i = 0; i < ns; i++)
        if (rs[i]->inpptr < rs[i]->inpend) {
          for (int j = 0; j < ns; j++) mem_free(sb[j]);
          err_raise("corrupt stream: a part's %s stream has bytes after its end", name[i]);
        }
      for (int i = 0; i < ns; i++) mem_free(sb[i]), rs[i]->mem_open(nullptr, 0), rs[i]->memio = false;
    }
    for (int i = 0; i < ns; i++)
      for (int s = 0; s < 32; s++) this->tc_bits[s] += rs[i]->tc_bits[s], this->tc_syms[s] += rs[i]->tc_syms[s];
  }
  // (version 136, compressing) where a split part's luma is cut into bands
  // (split_planes()'s k: a band from k/64 of its MCU rows down, bv luma
  // rows each; version 137: up to three such, m), the number m returned,
  // their k in lk. Each MCU row's decompression time guessed from its
  // blocks and their nonzero coefficients (fitted on 11 large photographs'
  // per-thread times: the luma 3.25 us a block and 0.93 a coefficient, a
  // chroma plane 3.67 and 1.39, within 10 % and 25 %; a 4:4:4 part's, its
  // first chroma plane of nine tenths of the luma's blocks or more, fitted
  // on one CPU's times of 67 photographs: the luma 1.5 us a block and 1.0
  // a coefficient, 8.1 and 0.63 where its edges are coded place by place
  // (epf_), a chroma plane 3.25 and 0.88, with epf_ 4.0 and 1.13. With the
  // first weights a 4:4:4 part's chroma was guessed 1.2 to 1.4 times as slow
  // as it is, so that its last luma band took the most rows and the longest;
  // with the second, a subsampled part's first band took too many: 1.5 MP
  // photographs 5 to 12 % slower), and the part's time
  // for the cuts simulated row by row: each band's rows done one after
  // another from the start, Cb's each after its own row before and the
  // luma's row, Cr's after Cb's row too; and no less than all of the
  // part's work over kLbCpu CPUs. The cuts taking the least time, more
  // bands only where they save a sixteenth of the time with fewer or more
  // (else their bytes for too little time): a 4:2:0 photograph's luma in
  // three or four bands, a 4:4:4 one's first band small (its chroma, as
  // much work as the luma, follows its rows), none where the chroma takes
  // as long as the luma
  // (version 139) No cut in a luma that takes the match model where more
  // than kVmBand thousandths of its blocks of kVoNz nonzero AC values or
  // more are one before them again (vm0_): each band's blocks its own
  // match model's, mma.jpg (551 thousandths) in four bands 3.5 % larger,
  // decompressing in 2.9 s on four CPUs instead of 5.9; a photograph of
  // sea and clouds (1) 0.12 % larger, 3.8 s instead of 6.0
  static const int kLbMin = 4, kLbMax = 60, kLbMax3 = 3, kLbCpu = 4;
  static const i64 kVmBand = 32;
  int lb_pick(int bv, int* lk) const {
    const int rows = pl[0].h / bv;
    if (rows < 2 || npl > 4 || (vmf_[0] && vm0_ > kVmBand)) return 0;
    u64* const w = (u64*)mem_alloc(3 * (sz)rows * sizeof *w);  // (luma, Cb, Cr: each row's)
    memset(w, 0, 3 * (sz)rows * sizeof *w);
    u64 tot = 0;
    const bool f = npl > 1 && 10 * (u64)pl[1].w * (u64)pl[1].h >= 9 * (u64)pl[0].w * (u64)pl[0].h;  // (4:4:4)
    for (int c = 0; c < npl; c++) {
      const JPlane& p = pl[c];
      const int vr = q_max(1, p.h / rows), k = c < 2 ? c : 2;
      const bool e = c < 4 && epf_[c];
      const u64 wa = !f ? (c ? 8 : 7) : !c ? (e ? 65 : 12) : e ? 32 : 26, wb = !f ? (c ? 3 : 2) : !c ? (e ? 5 : 8) : e ? 9 : 7;
      for (int y = 0; y < p.h; y++) {
        const short* b = p.coef + (sz)y * (sz)p.w * 64;
        u64 nz = 0;
        for (sz i = 0; i < (sz)p.w * 64; i++) nz += b[i] != 0;
        const u64 v = wa * (u64)p.w + wb * nz;
        w[(sz)k * rows + q_min(y / vr, rows - 1)] += v, tot += v;
      }
    }
    const u64 floor = tot / kLbCpu;
    // (the part's time with bands from rows r[0..m-1])
    auto sim = [&](const int* r, int m) -> u64 {
      u64 lu = 0, cb = 0, cr = 0, mx = 0;
      int j = 0;
      for (int y = 0; y < rows; y++) {
        if (j < m && y == r[j]) mx = q_max(mx, lu), lu = 0, j++;
        lu += w[y];
        cb = q_max(cb, lu) + w[(sz)rows + y];
        cr = q_max(cr, cb) + w[2 * (sz)rows + y];
      }
      return q_max(q_max(q_max(mx, lu), cr), floor);
    };
    int r[kLbMax3] = {}, k[kLbMax3] = {};
    const u64 t0 = sim(r, 0);
    u64 tb = t0;
    int mb = 0;
    for (int m = 1; m <= kLbMax3; m++) {
      const int st = m == 3 ? 2 : 1;  // (three cuts in steps of 2/64)
      u64 tm = ~(u64)0;
      int km[kLbMax3];
      // (each k from kLbMin, kLbMin apart, the last at most kLbMax)
      k[0] = kLbMin;
      for (int i = 1; i < m; i++) k[i] = k[i - 1] + kLbMin;
      for (;;) {
        bool ok = k[m - 1] <= kLbMax;
        for (int i = 0; i < m && ok; i++) {
          r[i] = rows * k[i] / 64;
          ok = r[i] >= 1 && r[i] < rows && (!i || r[i] > r[i - 1]);
        }
        if (ok) {
          const u64 t = sim(r, m);
          if (t < tm) {
            tm = t;
            for (int i = 0; i < m; i++) km[i] = k[i];
          }
        }
        // (the next: the last k up, else the one before it up and those
        // after it kLbMin apart)
        int i = m - 1;
        k[i] += st;
        while (i > 0 && k[i] > kLbMax - (m - 1 - i) * kLbMin) {
          i--;
          k[i] += st;
          for (int j = i + 1; j < m; j++) k[j] = k[j - 1] + kLbMin;
        }
        if (k[0] > kLbMax - (m - 1) * kLbMin) break;
      }
      if (tm < tb && 16 * (tb - tm) >= tb) {
        tb = tm, mb = m;
        for (int i = 0; i < m; i++) lk[i] = km[i];
      }
    }
    mem_free(w);
    return mb;
  }
  // (version 136) a chroma plane's row waits for the luma rows it reads (v):
  // a luma in bands (version 137: up to four), those of each band from its
  // gate (each band before it whole, as the rows before came)
  bool luma_wait(i64 v) {
    if (!lbn_ || v <= lbr_[0]) return gate_->wait(v);
    if (!gate_->wait(lbr_[0])) return false;
    for (int i = 0; i < lbn_; i++) {
      const i64 e = i + 1 < lbn_ ? lbr_[i + 1] : v;
      if (!lbg_[i]->wait(q_min(v, e) - lbr_[i])) return false;
      if (v <= e) break;
    }
    return true;
  }
  // (version 136, the lower luma band's state, in its thread or after the
  // upper band) its rows of the luma, its error kept; its gate stopped at
  // the end, so that a chroma state waiting on rows it did not code stops
  static void* lb_run(void* a) {
    // ((version 137) and the bands after it in its group, lb_next_'s: after
    // an error none, their gates stopped too)
    for (JModel* m = (JModel*)a; m; m = m->lb_next_) {
      ErrTrap t;
      if (!setjmp(t.jb)) {
        err_push(t);
        m->code_plane(m->bw_prec_, 0, m->bw_keep_);
        err_pop(t);
      } else {
        m->bw_err_ = 1;
        memcpy(m->bw_why_, t.why, sizeof m->bw_why_);
      }
      if (m->gate_) m->gate_->halt();
      if (m->bw_err_) {
        for (JModel* n = m->lb_next_; n; n = n->lb_next_)
          if (n->gate_) n->gate_->halt();
        break;
      }
    }
    return nullptr;
  }
  // (version 137) the luma's bands (this state's rows to lr[0], then each
  // band's, nb of them, to the next band's or h) in ng groups, ng no more
  // than g, of bands one after another, the largest group's rows as few as
  // can be: head[k] group k's first band (0 this state's rows, i + 1 band
  // i's), head[ng] nb + 1
  static int lb_groups(const int* lr, int nb, int h, int g, int* head) {
    const int nu = nb + 1;
    int rows[kLbMax3 + 1];
    for (int u = 0; u < nu; u++) rows[u] = (u < nb ? lr[u] : h) - (u ? lr[u - 1] : 0);
    if (g >= nu) {
      for (int u = 0; u <= nu; u++) head[u] = u;
      return nu;
    }
    // (each set of g - 1 of the nu - 1 places between bands)
    int best = -1, bm = 0;
    for (int m = 0; m < 1 << (nu - 1); m++) {
      if (__builtin_popcount((unsigned)m) != g - 1) continue;
      int big = 0, cur = 0;
      for (int u = 0; u < nu; u++) {
        cur += rows[u];
        if (u == nu - 1 || (m >> u & 1)) big = q_max(big, cur), cur = 0;
      }
      if (best < 0 || big < best) best = big, bm = m;
    }
    int n = 0;
    head[n++] = 0;
    for (int u = 0; u < nu - 1; u++)
      if (bm >> u & 1) head[n++] = u + 1;
    head[n] = nu;
    return n;
  }
  // (version 101) -b: a part coded in two bands, each beside the other. A
  // part of kBandMin blocks or more, of 2 kBandRows MCU rows or more, each
  // plane of whole MCU rows, that takes nothing from parts before or after
  // it but its tables (no kept part's blocks, no edges of parts before it:
  // a part's own are kept for later ones as ever, edge_push()), not cut,
  // without gaps or offsets, its luma without the match model (whose
  // blocks would be each band's own: mma.jpg 2.3 % larger so; a chroma
  // plane's may, each band's its own; since version 139 the luma's may
  // too, lb_pick() then cutting none where its blocks are often seen
  // before): its rows split at its middle MCU row
  // (each plane's first row of the second band in r, band_rows(): 0, not
  // so). The first band is coded by this state, the second by bw_, each a
  // part of its own (the first band's last row no context of the second's
  // first), each split as the part is (split_planes(): its luma and its
  // chroma by two states, beside each other) or not. Their streams, in
  // memory: of the first band, its luma (or all its planes) and its
  // chroma, then of the second, each one's length (5 bytes as they are),
  // then each one's bytes, compressing after all are coded, decompressing
  // read before any is (as split_planes()'s two).
  static const u64 kBandMin = (u64)1 << 17, kBandMinB = (u64)1 << 15;  // (kBandMinB: version 138's, split_min())
  static const int kBandRows = 16;
  template <class JI>
  bool band_rows(const JI& ji, int* r) const {
    if (!bands_ || bw_is_ || cw_is_ || tcon_ || sc_on || ks_on || ji.cut || mtcc_ || (vmf_[0] && !lb_v139_) || npl < 1 || npl > 4) return false;
    u64 n = 0;
    for (int c = 0; c < npl; c++) {
      const JPlane& p = pl[c];
      if (p.gdead || mtif_[c] || p.top || p.lft || p.tlc || p.trc || p.lside || p.prev) return false;
      n += (u64)pl[c].w * (u64)pl[c].h;
    }
    if (n < (lb_v138_ && (split_ || npl == 1) ? kBandMinB : kBandMin)) return false;
    const int v0 = npl > 1 ? ji.vs[0] : 1;
    if (v0 < 1 || pl[0].h % v0) return false;
    const int rows = pl[0].h / v0;
    for (int c = 1; c < npl; c++)
      if (ji.vs[c] < 1 || (i64)pl[c].h != (i64)rows * ji.vs[c]) return false;
    if (rows < 2 * kBandRows) return false;
    for (int c = 0; c < npl; c++) r[c] = rows / 2 * (npl > 1 ? ji.vs[c] : 1);
    return true;
  }
  // the second band's state (bw_), started as this one was
  void bw_new() {
    bw_ = bw_make("the second band's model", vcl_[1]);
    bw_->vcl_[0] = vcl_[2];
  }
  // a band's state, started as this one was, its trials' choices l's
  JModel* bw_make(const char* what, const JVcList& l) {
    JModel* b = (JModel*)tc_map(sizeof(JModel), what);
    b->Init();
    b->bw_is_ = true;
    b->tc_verbose = this->tc_verbose;
    b->eb_v130_ = this->eb_v130_, b->ct_v134_ = this->ct_v134_, b->zx_v151_ = this->zx_v151_;  // (its start by them)
    b->pg_ = pg_;
    b->start(this->rated_);
    b->vc117_ = vc117_, b->vcq_ = l.p, b->vcn_ = ENC ? 0 : l.n, b->dp_v120_ = dp_v120_, b->cs_v121_ = cs_v121_, b->dl_v122_ = dl_v122_, b->cc_v123_ = cc_v123_, b->dr_v124_ = dr_v124_, b->dc_v141_ = dc_v141_, b->px_v142_ = px_v142_, b->px_v143_ = px_v143_, b->px_v144_ = px_v144_, b->px_v145_ = px_v145_, b->px_v146_ = px_v146_, b->px_v147_ = px_v147_, b->px_v148_ = px_v148_, b->px_v149_ = px_v149_, b->np_v129_ = np_v129_, b->fs_v132_ = fs_v132_, b->fs_v133_ = fs_v133_;
    return b;
  }
  // (version 137) the state of the luma's band i + 2 (split_planes()):
  // bw_, then bx_[0] and [1] (their trials' choices vcl_[4] and [5])
  JModel* lb_state(int i) {
    if (!i) {
      if (!bw_) bw_new();
      return bw_;
    }
    JModel*& b = bx_[i - 1];
    if (!b) b = bw_make(i == 1 ? "the third band's model" : "the fourth band's model", vcl_[3 + i]);
    return b;
  }
  // a plane's two rows of side information (planes_open()'s), zeroed; and
  // freed
  static void band_side(JPlane& p) {
    const sz r = ((sz)p.w + 1) * 2;
    p.border = (i16(*)[32])mem_alloc(r * sizeof *p.border), memset(p.border, 0, r * sizeof *p.border);
    p.dcres = (i16*)mem_alloc(r * sizeof *p.dcres), memset(p.dcres, 0, r * sizeof *p.dcres);
    p.eerr = (u8(*)[14])mem_alloc(r * sizeof *p.eerr), memset(p.eerr, 0, r * sizeof *p.eerr);
    p.mask = (u64*)mem_alloc(r * sizeof *p.mask), memset(p.mask, 0, r * sizeof *p.mask);
    p.act = (u16*)mem_alloc(r * sizeof *p.act), memset(p.act, 0, r * sizeof *p.act);
    p.cfl = (i64(*)[4])mem_alloc(r * sizeof *p.cfl), memset(p.cfl, 0, r * sizeof *p.cfl);
    p.lerr = (JLocErr*)mem_alloc(r * sizeof *p.lerr), memset(p.lerr, 0, r * sizeof *p.lerr);
    p.dpx = (i16(*)[64])mem_alloc(r * sizeof *p.dpx);
    p.dpt = (const short**)mem_alloc(r * sizeof *p.dpt), memset(p.dpt, 0, r * sizeof *p.dpt);
  }
  static void band_unside(JPlane& p) {
    mem_free(p.border), mem_free(p.dcres), mem_free(p.eerr), mem_free(p.mask), mem_free(p.act), mem_free(p.cfl), mem_free(p.lerr);
    mem_free(p.dpx), mem_free(p.dpt);
    p.border = nullptr, p.dcres = nullptr, p.eerr = nullptr, p.mask = nullptr, p.act = nullptr, p.cfl = nullptr, p.lerr = nullptr;
    p.dpx = nullptr, p.dpt = nullptr;
  }
  // (the second band's state) its planes: split, its luma here and its
  // chroma by its chroma state, in a thread (or after the luma, as
  // split_planes()); else each here
  void band_code() {
    const int prec = bw_prec_, keep = bw_keep_;
    if (!split_) {
      for (int c = 0; c < npl; c++) code_plane(prec, c, keep);
      return;
    }
    ErrTrap t;
    if (setjmp(t.jb)) {
      const bool g = gate_ != nullptr;
      cw_stop();
      if (g) gs_.close();
      gate_ = cw_->gate_ = nullptr;
      if (t.code != 1 && err_trap_) err_jump(*err_trap_, t.code);
      err_raise_s(t.why);
    }
    err_push(t);
    thr_on_ = false;
    gs_.open();
    gate_ = cw_->gate_ = &gs_;
    thr_on_ = thr_.start(cw_run, cw_, (sz)8 << 20);
    if (!thr_on_) gate_ = cw_->gate_ = nullptr, gs_.close();
    code_plane(prec, 0, keep);
    err_pop(t);
    if (thr_on_) {
      thr_.join();
      thr_on_ = false;
    } else
      cw_run(cw_);
    if (gate_) gs_.close();
    gate_ = cw_->gate_ = nullptr;
    if (cw_->cw_err_) err_raise_s(cw_->cw_why_);
  }
  // (the second band's state, in its thread) band_code(), its error kept
  static void* band_run(void* a) {
    JModel* m = (JModel*)a;
    ErrTrap t;
    if (!setjmp(t.jb)) {
      err_push(t);
      m->band_code();
      err_pop(t);
    } else {
      m->bw_err_ = 1;
      memcpy(m->bw_why_, t.why, sizeof m->bw_why_);
    }
    return nullptr;
  }
  void band_planes(int prec, int keep, const int* r) {
    if (!bw_) bw_new();
    JModel* const B = bw_;
    JModel* const S[2] = {this, B};
    const bool sp = split_;
    for (int b = 0; b < 2; b++) {
      if (!S[b]->lrc_) S[b]->lrc_ = (tc_rc<f_DEC>*)tc_map(sizeof(tc_rc<f_DEC>), "the luma's coder");
      if (sp && !S[b]->cw_) S[b]->cw_new();
    }
    const int ns = sp ? 4 : 2;
    tc_rc<f_DEC>* const rs[4] = {lrc_, sp ? (tc_rc<f_DEC>*)cw_ : B->lrc_, sp ? B->lrc_ : nullptr, sp ? (tc_rc<f_DEC>*)B->cw_ : nullptr};
    u8* volatile sb[4] = {nullptr, nullptr, nullptr, nullptr};
    // the part's planes; the second band's, B's: its rows of them, its own
    // side information (set after the setjmp)
    JPlane full[4];
    for (int c = 0; c < npl; c++) full[c] = pl[c];
    B->img_from(*this);
    for (int c = 0; c < npl; c++) {
      JPlane& p = B->pl[c];
      p.border = nullptr, p.dcres = nullptr, p.eerr = nullptr, p.mask = nullptr, p.act = nullptr, p.cfl = nullptr, p.lerr = nullptr;
      p.dpx = nullptr, p.dpt = nullptr;
    }
    volatile bool bon = false;  // (B's thread runs)
    ErrTrap t;
    if (setjmp(t.jb)) {
      // an error (the streams cut short, the first band's): the threads
      // stopped, the part's planes the run's alone again, then the error on
      __atomic_store_n(&bhalt_, 1, __ATOMIC_RELEASE);
      const bool g = gate_ != nullptr;
      cw_stop();
      if (g) gs_.close();
      if (bon) bthr_.join();
      gate_ = nullptr;
      if (cw_) cw_->gate_ = nullptr;
      this->rewire(this), B->rewire(B);
      for (int c = 0; c < npl; c++) band_unside(B->pl[c]), pl[c] = full[c];
      for (int b = 0; b < 2 && sp; b++) S[b]->cw_->img_clear(), S[b]->cw_->halt_ = nullptr;
      B->img_clear(), B->halt_ = nullptr;
      for (int i = 0; i < ns; i++) mem_free(sb[i]), mem_free(rs[i]->mem_take());
      if (t.code != 1 && err_trap_) err_jump(*err_trap_, t.code);
      err_raise_s(t.why);
    }
    err_push(t);
    B->img_total_ = B->img_luma_ = 0, B->split_ = sp;
    for (int c = 0; c < npl; c++) {
      JPlane& p = B->pl[c];
      const int r0 = r[c];
      p.coef = full[c].coef + (sz)r0 * (sz)p.w * 64, p.nz77 = full[c].nz77 + (sz)r0 * (sz)p.w;
      p.h = full[c].h - r0;
      p.dc_h = q_max(q_min(full[c].dc_h - r0, p.h), 0), p.ac_h = q_max(q_min(full[c].ac_h - r0, p.h), 0);
      if (p.rsv) p.rsv += r0;
      band_side(p);
      B->img_total_ += (u64)p.w * (u64)p.h;
      if (!c) B->img_luma_ = B->img_total_;
      JPlane& q = pl[c];
      q.h = r0, q.dc_h = q_min(q.dc_h, r0), q.ac_h = q_min(q.ac_h, r0);
    }
    B->state_open(sp ? B->img_luma_ : B->img_total_, sp ? B->img_total_ : 0);
    if (sp)
      for (int b = 0; b < 2; b++) {
        JModel* const W = S[b]->cw_;
        W->state_open(S[b]->img_total_ - S[b]->img_luma_, S[b]->img_total_);
        W->img_from(*S[b]);
        W->cw_prec_ = prec, W->cw_keep_ = keep, W->cw_err_ = 0, W->crs_ = nullptr;
      }
    if (!ENC) {
      const u64 pb = this->n_in;
      u64 n[4];
      for (int i = 0; i < ns; i++) {
        n[i] = 0;
        for (int k = 0; k < 5; k++) n[i] = n[i] << 8 | this->plain_byte(0);
      }
      for (int i = 0; i < ns; i++) {
        sz room = 0;
        for (u64 k = 0; k < n[i];) {
          if (k == room) {
            room = room ? 2 * room : 1 << 16;
            sb[i] = (u8*)mem_realloc(sb[i], room);
          }
          const sz m = (sz)(q_min<u64>(n[i], room) - k);
          this->rc_Bytes(sb[i] + k, m);  // (rc_Byte()'s, four at a time)
          k += m;
        }
      }
      for (int i = 0; i < ns; i++) rs[i]->mem_open(sb[i], (sz)n[i]);
      if (pg_) pg_->widen(pb, this->n_in - pb);
    } else
      for (int i = 0; i < ns; i++) rs[i]->mem_open(nullptr, 0);
    for (int i = 0; i < ns; i++) {
      const bool v = this->tc_verbose;
      rs[i]->Init();
      rs[i]->tc_verbose = v;
      rs[i]->rc_Init();
    }
    this->rewire(lrc_), B->rewire(B->lrc_);
    // the second band's thread, then the first band's chroma's
    __atomic_store_n(&bhalt_, 0, __ATOMIC_RELEASE);
    B->halt_ = &bhalt_;
    if (sp) B->cw_->halt_ = &bhalt_;
    B->bw_prec_ = prec, B->bw_keep_ = keep, B->bw_err_ = 0;
    bon = bthr_.start(band_run, B, (sz)8 << 20);
    thr_on_ = false;
    if (sp) {
      gs_.open();
      gate_ = cw_->gate_ = &gs_;
      thr_on_ = thr_.start(cw_run, cw_, (sz)8 << 20);
      if (!thr_on_) gate_ = cw_->gate_ = nullptr, gs_.close();
    }
    if (sp)
      code_plane(prec, 0, keep);
    else
      for (int c = 0; c < npl; c++) code_plane(prec, c, keep);
    err_pop(t);
    if (thr_on_) {
      thr_.join();
      thr_on_ = false;
    } else if (sp)
      cw_run(cw_);
    if (gate_) gs_.close();
    gate_ = nullptr;
    if (sp) cw_->gate_ = nullptr;
    if (bon)
      bthr_.join();
    else
      band_run(B);
    this->rewire(this), B->rewire(B);
    // (the part's last row's side information, B's, where edge_push()
    // reads it)
    for (int c = 0; c < npl; c++) {
      JPlane& p = B->pl[c];
      JSide e;
      if (p.h)
        for (int bx = 0; bx < p.w; bx++) p.side_get(p.ri(bx, p.h - 1), e), full[c].side_put(full[c].ri(bx, full[c].h - 1), e);
      band_unside(p), pl[c] = full[c];
    }
    for (int b = 0; b < 2 && sp; b++) S[b]->cw_->img_clear(), S[b]->cw_->halt_ = nullptr;
    B->img_clear(), B->halt_ = nullptr;
    const char* why = sp && cw_->cw_err_ ? cw_->cw_why_ : B->bw_err_ ? B->bw_why_ : nullptr;
    if (why) {
      for (int i = 0; i < ns; i++) mem_free(sb[i]), mem_free(rs[i]->mem_take());
      err_raise_s(why);
    }
    if (ENC) {
      sz n[4];
      for (int i = 0; i < ns; i++) rs[i]->rc_Quit(), n[i] = rs[i]->mem_len();
      for (int i = 0; i < ns; i++)
        for (int k = 4; k >= 0; k--) this->plain_byte((u32)((u64)n[i] >> (8 * k) & 255));
      for (int i = 0; i < ns; i++) {
        const u8* p = rs[i]->mem_b;
        for (sz k = 0; k < n[i]; k++) this->rc_Byte(p[k]);
        mem_free(rs[i]->mem_take());
      }
    } else {
      for (int i = 0; i < ns; i++)
        if (rs[i]->inpptr < rs[i]->inpend) {
          for (int j = 0; j < ns; j++) mem_free(sb[j]);
          err_raise("corrupt stream: a band's stream %d has bytes after its end", i);
        }
      for (int i = 0; i < ns; i++) mem_free(sb[i]), rs[i]->mem_open(nullptr, 0), rs[i]->memio = false;
    }
    for (int i = 0; i < ns; i++)
      for (int s = 0; s < 32; s++) this->tc_bits[s] += rs[i]->tc_bits[s], this->tc_syms[s] += rs[i]->tc_syms[s];
  }
  // the sets' trial and meters off after a part's planes
  void planes_end() {
    vs_[0] = vs_[1] = vs_[2] = 0, vt_ = 0;
    memset(kbf_, 0, sizeof kbf_);
    this->v_ac.dry = this->v_ed.dry = this->v_dc.dry = false;
    this->v_ah.dry = this->v_eh.dry = this->v_dh.dry = false;
    vmeter(false);
  }
  static const u64 kVtMin = 4096;
  // version 51's predictions and contexts (JPlane::l51) in an image of this
  // many blocks or more: in fewer their errors and contexts have too few
  // blocks to learn from (the corpus's images of 72 to 160 blocks 1 to 3
  // bytes larger with them)
  static const u64 kL51Min = 512;
  // the trial's blocks at most (rounded up to whole rows): on the 56
  // photographs as small as with none, a smooth photograph of 20 MP at
  // quality 99 0.2 % smaller (its other set taken sooner), and the trial
  // of a large image shorter
  static const u64 kVtMax = 16384;
  // a sequence's planes of an index coded in both sets (on 7 sequences 4:
  // 1.09 % smaller, 6: 1.10 %, 8: 1.10 %, 12: 1.15 %; each such frame takes
  // about twice its time)
  static const int kVsN = 6;
  // an image of this many blocks or more: the value tables on 2 MB pages
  // (Model::vhuge(); one of fewer reaches too few of their rows, and would
  // take a page of 2 MB where it took one of 4 KB)
  static const u64 kHugeMin = (u64)1 << 17;
  // the other set if it took fewer bits by more than 1/256 (on 56
  // photographs a margin of 0 took the other set where it then lost, of 2
  // or 4 left it where it would win)
  static bool vpick(u64 h, u64 a) { return h * 256 < a * 255; }
  // version 16: whether a plane is quantized finely enough to try the other
  // set (as the trial and the sets it chose): its 63 AC steps (at 8 bits of
  // precision) summing to at most kVtQ, a quality of about 90 or more by the
  // IJG luma table. A plane quantized coarser takes ac, ed and dc: there the
  // trials chose by the noise of their few rows (on 94 files, 1,381 bytes
  // smaller, and the other set's memory and the trial's time saved)
  static const u64 kVtQ = 800;
  static bool vfine(const JPlane& P, int prec) {
    u64 s = 0;
    for (int k = 1; k < 64; k++) s += (u64)(u32)P.q[k];
    if (prec > 8) s >>= prec - 8;
    return s <= kVtQ;
  }
  // (version 117) compressing: a trial's entry (its choice 0 until its
  // end), its index
  u32 vc_push() {
    if (vcn_ == vcr_) vcr_ = vcr_ ? 2 * vcr_ : 8, vcp_ = (u8*)mem_realloc(vcp_, vcr_);
    vcp_[vcn_] = 0;
    return vcn_++;
  }
  // compressing: family k's other set codes from here on in this state (or
  // runs in a sequence's frame, whose choice its bits make): each trial's
  // so far, where it ran, it must have learnt (vc_need())
  void vc_use(int k) {
    if (ENC) vcu_[k] = vcn_;
  }
  // compressing, at the run's end: each entry's bits 4 to 6
  void vc_need() {
    for (u32 i = 0; i < vcn_; i++)
      for (int k = 0; k < 3; k++)
        if (i < vcu_[k]) vcp_[i] |= (u8)(16 << k);
  }
  // the six value families' meters on (their costs from 0) or off
  void vmeter(bool on) {
    this->v_ac.meter = this->v_ed.meter = this->v_dc.meter = on;
    this->v_ah.meter = this->v_eh.meter = this->v_dh.meter = on;
    this->v_ac.cost = this->v_ed.cost = this->v_dc.cost = 0;
    this->v_ah.cost = this->v_eh.cost = this->v_dh.cost = 0;
  }
  // a value of family a, or of h, its other set, if this plane took it
  // (vs_[k]); while the plane's trial is on, the other one learns it too
  template <class FA, class FH, class V>
  INLINE i32 vpair(FA& a, FH& h, int k, const V& D, i32 v, bool mz, i32 p8, i32 s8, i32 mu8, i32 err) {
    px_line(a, h, k);
    if (vs_[k]) {
      h.make_select(D);
      v = h.value(v, mz, p8, s8, mu8, err);
      if (vt_ >> k & 1) {
        a.make_select(D);
        a.value(v, mz, p8, s8, mu8, err);
      }
      return v;
    }
    a.make_select(D);
    v = a.value(v, mz, p8, s8, mu8, err);
    if (vt_ >> k & 1) {
      h.make_select(D);
      h.value(v, mz, p8, s8, mu8, err);
    }
    return v;
  }

  // vpair()'s contexts made ahead (of a value to come): X[0] the family's
  // that codes it, X[1] the other's (while the plane's trial is on); vpre()
  // their rows on their way into the cache, vpair_x() the value coded
  template <class FA, class FH, class V>
  INLINE void vmake(const FA& a, const FH& h, int k, const V& D, jvx* X) const {
    if (vs_[k]) {
      h.make_x(D, X[0]);
      if (vt_ >> k & 1) a.make_x(D, X[1]);
    } else {
      a.make_x(D, X[0]);
      if (vt_ >> k & 1) h.make_x(D, X[1]);
    }
  }
  template <class FA, class FH>
  INLINE void vpre(const FA& a, const FH& h, int k, const jvx* X) const {
    if (vs_[k]) {
      h.pre(X[0]);
      if (vt_ >> k & 1) a.pre(X[1]);
    } else {
      a.pre(X[0]);
      if (vt_ >> k & 1) h.pre(X[1]);
    }
  }
  template <class FA, class FH, class V>
  INLINE i32 vpair_x(FA& a, FH& h, int k, const V& D, const jvx* X, i32 v, bool mz, i32 p8, i32 s8, i32 mu8, i32 err) {
    px_line(a, h, k);
    if (vs_[k]) {
      h.select_x(D, X[0]);
      v = h.value(v, mz, p8, s8, mu8, err);
      if (vt_ >> k & 1) {
        a.select_x(D, X[1]);
        a.value(v, mz, p8, s8, mu8, err);
      }
      return v;
    }
    a.select_x(D, X[0]);
    v = a.value(v, mz, p8, s8, mu8, err);
    if (vt_ >> k & 1) {
      h.select_x(D, X[1]);
      h.value(v, mz, p8, s8, mu8, err);
    }
    return v;
  }

  // (version 134) The 7x7 count (6 bits) first decides whether it is T =
  // 2^k or more, k by its prediction pred and class (ek_; 6: no such
  // decision, the tree as before): no, then the tree's subtree of [0, T)
  // (k decisions); yes, the tree from its root, but for the decision
  // whose 0 is [0, T). The question is node 64 + k of nz's 72, the tree's
  // 1-63 the same. Each pred's k, of 0-4 or 6, is the one that would have
  // taken the fewest decisions over the counts so far (eh_[cls][pred]: by
  // bit length, halved at each choice), chosen every 1024th count of the
  // class; first that over the training set (ek0()). main.jpg saved
  // again at quality 75: 6 decisions a count become 2.44, A10's 5.19.
  u8 ek_[2][64];
  u16 eh_[2][64][8];
  u32 en_[2];
  static int ek0(int p) { return p == 0 ? 0 : p == 1 ? 1 : p < 4 ? 2 : p < 9 ? 3 : p < 24 ? 4 : 6; }
  void ek_init() {
    for (int c = 0; c < 2; c++)
      for (int p = 0; p < 64; p++) ek_[c][p] = (u8)ek0(p);
    memset(eh_, 0, sizeof eh_), en_[0] = en_[1] = 0;
  }
  INLINE int ekind(const H_nz_v& d) const { return this->ct_v134_ ? ek_[d.cls][d.pred < 63 ? d.pred : 63] : 6; }
  INLINE int ekind(const H_ne_v&) const { return 6; }
  INLINE void eupd(const H_nz_v& d, u32 v) {
    if (!this->ct_v134_) return;
    const int c = d.cls;
    eh_[c][d.pred < 63 ? d.pred : 63][v ? 32 - __builtin_clz(v) : 0]++;
    if (++en_[c] & 1023) return;
    for (int p = 0; p < 64; p++) {
      u16* h = eh_[c][p];
      u32 n = 0;
      for (int b = 0; b < 7; b++) n += h[b];
      // decisions: 6 without; with k, 1 + k below T, 6 below 2T, 7 above
      u32 best = 6 * n, bk = 6, lo = 0;
      for (int k = 0; k < 5; k++) {
        lo += h[k];
        const u32 at = h[k + 1], hi = n - lo - at, cst = (u32)(1 + k) * lo + 6 * at + 7 * hi;
        if (cst < best) best = cst, bk = (u32)k;
      }
      ek_[c][p] = (u8)bk;
      for (int b = 0; b < 7; b++) h[b] >>= 1;
    }
  }
  INLINE void eupd(const H_ne_v&, u32) {}
  template <class F>
  INLINE u32 etree(F& f, int nbits, int k, u32 v) {
    if (k == 6) return (u32)this->tree(f, nbits, ENC ? (int)v : 0);
    f.fetch(64 + k);
    if (!f.bit(64 + k, ENC && (int)v >> k != 0)) {
      int node = 64 >> k;
      for (int i = k - 1; i >= 0; i--) node = node * 2 + f.bit(node, ENC && (v >> i & 1));
      return (u32)(node - 64);
    }
    int node = 1;
    const int fn = 1 << (5 - k);  // (the node of [0, 2T): its 1 known)
    for (int i = 5; i >= 0; i--) node = node * 2 + (i == k && node == fn ? 1 : f.bit(node, ENC && (v >> i & 1)));
    return (u32)(node - 64);
  }
  // (version 147) etree() with the candidate's count h: each decision's
  // hint state (f.hs) 1 or 2 while the count's decisions so far are h's
  // (h's here 0 or 1), then 3 where it went above h, 4 below
  template <class F>
  INLINE u32 etree_h(F& f, int nbits, int k, u32 v, int h) {
    f.hint_on();
    int st = 1;
    auto dec = [&](int node, int hb, bool b1) {
      f.hs = st == 1 ? 1 + hb : st;
      const int b = f.bit(node, b1);
      if (st == 1 && b != hb) st = b ? 3 : 4;
      return b;
    };
    int node = 1;
    if (k == 6) {
      for (int i = nbits - 1; i >= 0; i--) node = node * 2 + dec(node, h >> i & 1, ENC && (v >> i & 1));
      f.hs = 0;
      return (u32)(node - (1 << nbits));
    }
    f.fetch(64 + k);
    if (!dec(64 + k, h >> k != 0, ENC && (int)v >> k != 0)) {
      node = 64 >> k;
      for (int i = k - 1; i >= 0; i--) node = node * 2 + dec(node, h >> i & 1, ENC && (v >> i & 1));
    } else {
      const int fn = 1 << (5 - k);
      for (int i = 5; i >= 0; i--) node = node * 2 + (i == k && node == fn ? 1 : dec(node, h >> i & 1, ENC && (v >> i & 1)));
    }
    f.hs = 0;
    return (u32)(node - 64);
  }
  // a count of nonzeros: 6 bits (the interior) or 3 (an edge); h the
  // candidate's (version 147), -1 none
  template <class F, class D>
  u32 count(F& f, const D& d, int nbits, u32 v, int h = -1) {
    tcx X;
    f.make(d, X);
    f.select(X);
    v = h >= 0 ? etree_h(f, nbits, ekind(d), v, h) : etree(f, nbits, ekind(d), v);
    eupd(d, v);
    this->rco_->tc_syms[this->rco_->tc_stage]++;
    return v;
  }

  // (version 120) the pixels (64, 1/8 units, the DC's in, +-32767) of
  // the block whose coefficients are at b, of plane P: those P keeps in
  // place s of its rows (-1 none) if they are b's, else made into o
  static const i16* dp_px(const JPlane& P, const short* b, int s, i16* o) {
    if (s >= 0 && P.dpt[s] == b) return P.dpx[s];
    i32 px[64];
    j_idct(b, P.q, px);
    const i32 d8 = (i32)b[0] * P.q[0];
    for (int k = 0; k < 64; k++) o[k] = (i16)q_clamp<i32>(px[k] + d8, -32768, 32767);
    return o;
  }
  // the fits' inputs of sources 9 and 10 (out, 128 cells) of block (bx,
  // by): the directional prediction from the blocks above, to the left,
  // above-left and above-right (null none; the one above-right missing,
  // the one above's last column again), and it by the coherence; 0
  // without one of the other three (false); lp the luma's pixels inside a
  // chroma block (j_dir_pred(), null none)
  static bool dp_fill(const JPlane& P, int bx, int by, const short* a, const short* l, const short* al, const short* ar, const i32* lp, i32* out) {
    if (!a || !l || !al) {
      memset(out, 0, 128 * sizeof(i32));
      return false;
    }
    alignas(32) i16 ba[64], bl[64], bq[64], br[64];
    const i16* pa = dp_px(P, a, P.ri(bx, by - 1), ba);
    const i16* pl_ = dp_px(P, l, P.ri(bx - 1, by), bl);
    const i16* pq = dp_px(P, al, P.ri(bx - 1, by - 1), bq);
    const i16* pr = br;
    if (ar)
      pr = dp_px(P, ar, bx + 1 < P.w ? P.ri(bx + 1, by - 1) : -1, br);
    else
      for (int k = 0; k < 64; k++) br[k] = pa[(k & ~7) + 7];
    j_dir_pred(pq, pa, pr, pl_, lp, out);
    return true;
  }
  // (compressing) a plane's decisions coded by a thread of their own:
  // code_block() (its predictions, blends and contexts, which need only
  // the values, all known) hands each decision over (pp_*()), and the
  // thread codes it (pp_loop(): the families and the coder theirs alone
  // until pp_stop()), in the same order, each family's state the same at
  // each, so the archive the same (the coroutine's coder: its bytes past
  // its buffer put aside until the plane's end, CoroIo::spill_on()). The
  // match model's flags (mt_bit(): their counters code_block()'s, each bit
  // handed over with its probability), the value coders' match inputs and
  // histograms (each value's, PX_*; the histograms the thread's, a copied
  // block's values added by PP_HADD) go with them. Not for a plane of
  // fewer than kPpMin blocks, nor in the chroma states (whose threads
  // would take what is left of thr_free's before the luma)
  enum { PP_NZ = 1, PP_NE, PP_AC, PP_ED, PP_DC, PP_ROW, PP_BIT, PP_HADD, PP_END };
  // a value's extras (a PpExt after its jvx): its histogram the families'
  // (and a DC's prediction), the value added to it once coded (PX_ADDB:
  // jh_addb()'s), the match model on or off (PX_MON: on, mcv and mb)
  enum { PX_HF = 1, PX_ADD = 2, PX_ADDB = 4, PX_MT = 8, PX_MON = 16 };
  // (a value's: sel's bit 0 vs_[k], bit 1 the trial's (two jvx after it,
  // else one), bit 2 whether it may be zero, bit 3 whether it takes the
  // prefix counters, whose hash (px_hash()) pxa | pxb << 16; bit 6 whether
  // its predictions (jzx) follow the rest)
  struct PpHead {
    u32 len;
    u8 t, sel;  // kind; the sets
    u16 pxa;
    i32 v, p8, s8, mu8, err;
    u8 xf, mb;  // a value's extras (PX_*), the match's state (jv_fam's mb)
    u16 pxb;
  };
  static constexpr int64_t kPpRing = (int64_t)1 << 22;
  static constexpr u64 kPpMin = 4096;  // a plane's blocks, at least
  bool pp_start(int c) {
#if defined(PJPG_DUMP) || defined(PJ_PRIOR_DUMP)
    (void)c;
    return false;
#else
    if (!ENC || this->cw_is_) return false;
    if ((u64)pl[c].w * (u64)pl[c].h < kPpMin) return false;
    pp_buf_ = (u8*)malloc((sz)kPpRing);
    if (!pp_buf_) return false;
    pr_.open(pp_buf_, kPpRing);
    pp_err_ = 0, pp_why_[0] = 0, pp_st_ = (u8)this->rco_->tc_stage, pq_xf_ = 0;
    // (a coder not in memory: its bytes past the coroutine's buffer put
    // aside until the plane's end)
    if (!this->rco_->memio) this->rco_->spill_on();
    if (!pt_.start(pp_run, this, (sz)1 << 20)) {
      this->rco_->spill = false;
      pr_.close(), free(pp_buf_), pp_buf_ = nullptr;
      return false;
    }
    return pp_on_ = true;
#endif
  }
  // the thread stopped: its records all coded (abort: dropped), joined
  void pp_stop(bool abort) {
    if (!pp_on_) return;
    pp_on_ = false;
    if (!abort) {
      if (u8* p = pr_.put(sizeof(PpHead))) {
        PpHead h = {};
        h.len = sizeof h, h.t = PP_END;
        memcpy(p, &h, sizeof h);
      }
      pr_.give();
    } else
      pr_.halt();
    pt_.join();
    pr_.close(), free(pp_buf_), pp_buf_ = nullptr;
    if (this->rco_->spill) this->rco_->spill_off(abort || pp_err_);
    if (!abort && pp_err_) err_raise_s(pp_why_);
  }
  // every record so far coded (the families and the coder this thread's
  // until the next)
  void pp_drain() {
    pr_.give();
    if (!pr_.room.wait(pr_.wr)) pp_fail();
  }
  [[noreturn]] void pp_fail() {
    pp_stop(true);
    err_raise_s(pp_err_ ? pp_why_ : "internal: the coding thread stopped");
  }
  INLINE u8* pp_put(u32 n) {
    u8* p = pr_.put(n);
    if (!p) pp_fail();
    return p;
  }
  // a count's decision: its contexts made here (px: the prefix counters';
  // r: version 147's row, -1 none; hc: the candidate's count, -1 none)
  template <class F, class D>
  INLINE void pp_count(F& f, int t, const D& d, u32 v, bool px = false, int r = -1, int hc = -1) {
    u8* p = pp_put((u32)(sizeof(PpHead) + sizeof(tcx) + 7) & ~7u);
    PpHead h = {};
    h.len = (u32)(sizeof(PpHead) + sizeof(tcx) + 7) & ~7u, h.t = (u8)t, h.v = (i32)(v | (u32)ekind(d) << 8);
    if (px) {
      const u32 hv = px_hash(1);
      h.sel = 8, h.pxa = (u16)hv, h.pxb = (u16)(hv >> 16);
    }
    if (r >= 0) h.sel |= 16, h.pxa = (u16)r;
    if (hc >= 0) h.sel |= 32, h.mb = (u8)hc;
    eupd(d, v);
    memcpy(p, &h, sizeof h);
    tcx X;
    f.make(d, X);
    memcpy(p + sizeof h, &X, sizeof X);
  }
  // a value's (vpair()'s, k its family pair): its contexts made here (X:
  // made already)
  template <class FA, class FH, class V>
  INLINE void pp_value(const FA& a, const FH& h, int k, int t, const V& D, const jvx* X, i32 v, bool mz, i32 p8, i32 s8, i32 mu8, i32 err) {
    const int nx = (vt_ >> k & 1) ? 2 : 1;
    const bool zz = zon_ && k;  // (the predictions, after the extras)
    const u32 xo = (u32)(sizeof(PpHead) + nx * sizeof(jvx)), zo = xo + (pq_xf_ ? (u32)sizeof(PpExt) : 0), n = (u32)(zo + (zz ? sizeof(jzx) : 0) + 7) & ~7u;
    u8* p = pp_put(n);
    PpHead e = {};
    e.len = n, e.t = (u8)t, e.sel = (u8)(vs_[k] | (vt_ >> k & 1) << 1 | (u32)mz << 2 | (u32)zz << 6);
    e.v = v, e.p8 = p8, e.s8 = s8, e.mu8 = mu8, e.err = err;
    e.xf = pq_xf_, e.mb = pq_mb_;
    if (pxt_ && k < 2) {
      const u32 hv = px_hash(k);
      e.sel |= 8, e.pxa = (u16)hv, e.pxb = (u16)(hv >> 16);
    }
    memcpy(p, &e, sizeof e);
    if (X)
      memcpy(p + sizeof e, X, nx * sizeof(jvx));
    else {
      jvx Y[2];
      vmake(a, h, k, D, Y);
      memcpy(p + sizeof e, Y, nx * sizeof(jvx));
    }
    if (pq_xf_) memcpy(p + xo, &pq_, sizeof pq_), pq_xf_ = 0;
    if (zz) memcpy(p + zo, &zq_, sizeof zq_);
  }
  // (a value code_block() does not code: its block copied) its symbol
  // counted (the -v counts, at st) and the value added to its histogram
  void pp_hadd(int st, u32* hf, u32 bin, u8 xf) {
    const u32 n = (u32)(sizeof(PpHead) + sizeof(PpExt) + 7) & ~7u;
    u8* p = pp_put(n);
    PpHead e = {};
    e.len = n, e.t = PP_HADD, e.sel = (u8)st, e.xf = xf;
    PpExt x = {};
    x.hf = hf, x.hbin = bin;
    memcpy(p, &e, sizeof e), memcpy(p + sizeof e, &x, sizeof x);
  }
  // (code_block()'s, before a value) its extras: the match model on or off
  // (mt_on()'s), its histogram (and its prediction, a DC's) and what it adds
  INLINE void pp_mt(i32 cv) {
    pq_xf_ |= PX_MT;
    if (mtc_) pq_xf_ |= PX_MON, pq_.mcv = cv, pq_mb_ = (u8)mt_state();
  }
  INLINE void pp_hf(u32* hf, i32 hpc, u32 bin, bool b) {
    pq_xf_ |= PX_HF | PX_ADD | (b ? PX_ADDB : 0);
    pq_.hf = hf, pq_.hpc = hpc, pq_.hbin = bin;
  }
  // (after it) a value not coded (its block copied: pp_value() not called)
  // still counted and added to its histogram
  INLINE void pp_vdone(bool copied, int st) {
    if (copied) pp_hadd(st, pq_.hf, pq_.hbin, pq_xf_ & (PX_ADD | PX_ADDB));
    pq_xf_ = 0;
  }
  // a bit of the match model's (mt_bit()): f its probability
  void pp_bit(u32 f, int b) {
    u8* p = pp_put(sizeof(PpHead));
    PpHead e = {};
    e.len = sizeof e, e.t = PP_BIT, e.sel = pp_st_, e.p8 = (i32)b, e.v = (i32)f;
    memcpy(p, &e, sizeof e);
  }
  void pp_row(u64 nb) {
    u8* p = pp_put(sizeof(PpHead));
    PpHead h = {};
    h.len = sizeof h, h.t = PP_ROW, h.v = (i32)(u32)nb, h.p8 = (i32)(u32)(nb >> 32);
    memcpy(p, &h, sizeof h);
  }
  // the rows' rates, at each row (code_plane())
  void row_rates(u64 nb) {
    this->v_ac.boost(nb, tcon_), this->v_ed.boost(nb, tcon_), this->v_dc.boost(nb, tcon_);
    this->v_ah.boost(nb, tcon_), this->v_eh.boost(nb, tcon_), this->v_dh.boost(nb, tcon_);
    this->f_nz.rise(nb, tcon_), this->f_ne.rise(nb, tcon_), this->f_sd.rise(nb, tcon_), this->f_ctl.rise(nb, tcon_);
  }
  static void* pp_run(void* a) {
    ((JModel*)a)->pp_loop();
    return nullptr;
  }
  // (the thread) each record coded as code_block() would have, its stage
  // (the -v counts) as it would have set it
  template <class FA, class FH>
  static INLINE void pp_xon(FA& a, FH& h, const PpHead& e, const PpExt& x, bool dc) {
    if (e.xf & PX_HF) {
      a.hf = h.hf = x.hf;
      if (dc) a.hpc = h.hpc = x.hpc;
    }
    if (e.xf & PX_MT) {
      const bool on = e.xf & PX_MON;
      a.mon = h.mon = on;
      if (on) a.mcv = h.mcv = x.mcv, a.mb = h.mb = e.mb;
    }
  }
  static INLINE void pp_xadd(const PpHead& e, const PpExt& x) {
    if (!(e.xf & PX_ADD)) return;
    if (e.xf & PX_ADDB)
      jh_addb<JD_B>(x.hf, x.hbin);
    else
      jh_add(x.hf, x.hbin);
  }
  // a value: its extras first, its histogram's addition after
  template <class FA, class FH>
  INLINE void pp_vrec(FA& a, FH& h, int st, const PpHead& e, const u8* x, bool dc) {
    alignas(16) jvx X[2];
    const int nx = e.sel & 2 ? 2 : 1;
    memcpy(X, x, nx * sizeof(jvx));
    PpExt q = {};
    if (e.xf) memcpy(&q, x + nx * sizeof(jvx), sizeof q), pp_xon(a, h, e, q, dc);
    jzx z;
    if (e.sel & 64) memcpy(&z, x + nx * sizeof(jvx) + (e.xf ? sizeof q : 0), sizeof z), a.zx = h.zx = &z;
    this->stage(st), pp_vcode(a, h, e, X), this->rco_->tc_syms[st]++;
    pp_xadd(e, q);
  }
  template <class FA, class FH>
  INLINE void pp_vcode(FA& a, FH& h, const PpHead& e, const jvx* X) {
    a.pxl = h.pxl = nullptr;
    if (e.sel & 8) {
      const u32 hv = (u32)e.pxa | (u32)e.pxb << 16;
      if (e.sel & 1)
        h.pxl = px_at(hv), h.pxc = px_chk(hv);
      else
        a.pxl = px_at(hv), a.pxc = px_chk(hv);
    }
    const bool mz = e.sel & 4;
    if (e.sel & 1) {
      h.select(X[0]);
      h.value(e.v, mz, e.p8, e.s8, e.mu8, e.err);
      if (e.sel & 2) a.select(X[1]), a.value(e.v, mz, e.p8, e.s8, e.mu8, e.err);
    } else {
      a.select(X[0]);
      a.value(e.v, mz, e.p8, e.s8, e.mu8, e.err);
      if (e.sel & 2) h.select(X[1]), h.value(e.v, mz, e.p8, e.s8, e.mu8, e.err);
    }
  }
  template <class F>
  INLINE void pp_ccode(F& f, int nbits, int st, const PpHead& e, const u8* x) {
    tcx X;
    memcpy(&X, x, sizeof X);
    this->stage(st);
    f.select(X);
    if (e.sel & 8) px_take(f, (u32)e.pxa | (u32)e.pxb << 16);
    if (e.sel & 16) px_row(f, e.pxa);
    if (e.sel & 32)
      etree_h(f, nbits, e.v >> 8, (u32)(e.v & 255), e.mb);
    else
      etree(f, nbits, e.v >> 8, (u32)(e.v & 255));
    f.pxl = nullptr;
    this->rco_->tc_syms[st]++;
  }
  void pp_loop() {
    ErrTrap t;
    if (setjmp(t.jb)) {
      pp_err_ = 1;
      memcpy(pp_why_, t.why, sizeof pp_why_);
      pr_.halt();
      return;
    }
    err_push(t);
    for (;;) {
      const u8* p = pr_.take();
      if (!p) break;
      PpHead e;
      memcpy(&e, p, sizeof e);
      const u8* x = p + sizeof e;
      switch (e.t) {
        case PP_NZ: pp_ccode(this->f_nz, 6, STG_NZ, e, x); break;
        case PP_NE: pp_ccode(this->f_ne, 3, STG_NE, e, x); break;
        case PP_AC: pp_vrec(this->v_ac, this->v_ah, STG_AC, e, x, false); break;
        case PP_ED: pp_vrec(this->v_ed, this->v_eh, STG_ED, e, x, false); break;
        case PP_DC: pp_vrec(this->v_dc, this->v_dh, STG_DC, e, x, true); break;
        case PP_ROW: row_rates((u64)(u32)e.v | (u64)(u32)e.p8 << 32); break;
        case PP_BIT: {  // (mt_bit()'s)
          const u32 f = (u32)e.v;
          uint bb = (uint)e.p8;
          auto* r = this->rco_;
          this->stage(e.sel);
          if (r->tc_verbose) {
            const u32 p12 = f >> 3;
            r->tc_bits[r->tc_stage] += pj_cost12[bb ? 4096 - p12 : p12];
          }
          r->rc_Process(f, bb);
          break;
        }
        case PP_HADD: {
          PpExt q;
          memcpy(&q, x, sizeof q);
          this->rco_->tc_syms[e.sel]++;
          pp_xadd(e, q);
          break;
        }
        default:  // PP_END
          pr_.done();
          err_pop(t);
          return;
      }
    }
    err_pop(t);
  }
  // a stage of the -v counts: the coding thread's to set while it runs
  INLINE void cstage(int st) {
    if (ENC && pp_on_)
      pp_st_ = (u8)st;
    else
      this->stage(st);
  }
  void code_block(int ci, int bx, int by) {
    static const short zero[64] = {};
    JPlane& P = pl[ci];
    const int w = P.w, sx = P.sx, sy = P.sy;
    const bool luma = P.luma;
    const sz bi = (sz)by * w + bx;
    short* cur = P.coef + bi * 64;
    // the blocks above, to the left, above-left and above-right: of this
    // part, or past its first row or column of earlier ones (version 7)
    const bool top = by == 0, lft = bx == 0, rgt = bx + 1 == w;
    const bool has_a = !top || P.top, has_l = !lft || P.lft;
    const short* a = !top ? cur - (sz)w * 64 : P.top ? P.top + (sz)bx * 64 : zero;
    const short* l = !lft ? cur - 64 : P.lft ? P.lft + (sz)by * 64 : zero;
    const short* al = !top ? (!lft ? cur - (sz)w * 64 - 64 : P.lft ? P.lft + (sz)(by - 1) * 64 : nullptr)
                           : (!lft ? (P.top ? P.top + (sz)(bx - 1) * 64 : nullptr) : P.tlc);
    const short* ar = !rgt ? (!top ? cur - (sz)w * 64 + 64 : P.top ? P.top + (sz)(bx + 1) * 64 : nullptr) : top ? P.trc : nullptr;
    const bool has_al = al, has_ar = ar;
    if (!al) al = zero;
    if (!ar) ar = zero;
    const int ra = has_a ? P.ri(bx, by - 1) : 0, rl = has_l ? P.ri(bx - 1, by) : 0, rc = P.ri(bx, by);
    // version 40: the predictions' errors kept by this block and by those
    // above, to the left, above-left and above-right of this part (null
    // none)
    JLocErr* const le = P.lerr ? P.lerr + rc : nullptr;
    const JLocErr* const lea = le && !top ? P.lerr + P.ri(bx, by - 1) : nullptr;
    const JLocErr* const lel = le && !lft ? P.lerr + P.ri(bx - 1, by) : nullptr;
    const JLocErr* const leq = le && !top && !lft ? P.lerr + P.ri(bx - 1, by - 1) : nullptr;
    const JLocErr* const ler = le && !top && !rgt ? P.lerr + P.ri(bx + 1, by - 1) : nullptr;
    // (the means of theirs, j_loc_mean8(): f picks the row of 8)
    auto loc8 = [&](auto f, const i32* g, i32* m, i32* e) {
      j_loc_mean8(lea ? f(*lea) : nullptr, lel ? f(*lel) : nullptr, leq ? f(*leq) : nullptr, ler ? f(*ler) : nullptr, g, m, e);
    };
    bool dead_ac = false, dead_dc = false;  // a cut image's block past the cut (or one no scan reached, gaps)
    const bool gd = P.gap_dead(bx, by);
    if (P.cut_on || gd) {
      if (gd)
        dead_ac = dead_dc = true;
      else if (P.cut_mcu(bx, by) >= P.cut_k)
        dead_ac = P.cut_ac, dead_dc = P.cut_dc;
      // no scan reached it: zero, coded as nothing, and what later blocks
      // read of it zero
      if (!(P.ac_coded && !dead_ac && bx < P.ac_w && by < P.ac_h) && !(P.dc_coded && !dead_dc && bx < P.dc_w && by < P.dc_h)) {
        // (zero already, both ways: the decompressor's planes start so,
        // the compressor found them so, PjCoro::cut_dead_zero(),
        // gap_dead_zero(); written only if not, so that an image cut short
        // makes no pages past the cut)
        for (int k = 0; k < 64; k++)
          if (cur[k]) {
            memset(cur, 0, 64 * sizeof *cur);
            break;
          }
        P.nz77[bi] = 0, P.dcres[rc] = 0, P.mask[rc] = 0, P.act[rc] = 0;
        memset(P.eerr[rc], 0, sizeof P.eerr[rc]), memset(P.border[rc], 0, sizeof P.border[rc]);
        P.dpt[rc] = nullptr;
        if (!luma) memset(P.cfl[rc], 0, sizeof P.cfl[rc]);
        if (le) memset(le, 0, sizeof *le);
        return;
      }
    }
    const i32* q = P.q;
    const u64* qm = P.qm;
    const u32 cls = luma ? 0 : 1;
    const int ucls = (int)cls;
    PJ_TR("B %d %d %d\n", ci, bx, by);

    // chroma: the co-located luma blocks' statistics, the luma DCT at this
    // component's resolution, and the predictions of every coefficient from
    // it (and, for the second chroma component, from the first) with
    // locally fitted scales
    u32 lnz = 0, lact = 0;
    i64 lc[64] = {}, cc[64] = {};
    i32 pc8[64] = {}, pr8[64] = {};
    i64 cs1 = 0, cs2 = 0;  // (version 121) the scales (cs1 also source 11's)
    const bool has_cc = ci == 2 && pl[1].w == w && pl[1].h == P.h;
    // the luma's pixels at this chroma block's resolution (lc's; 8 cells
    // more, read by j_dir_pred()), if any
    alignas(32) i32 px[72];
    bool has_px = false;
    if (!luma) {
      const JPlane& lp = pl[0];
      u32 cnt = 0;
      memset(px, 0, sizeof px);
      for (int dy = 0; dy < sy; dy++)
        for (int dx = 0; dx < sx; dx++) {
          int x = bx * sx + dx, y = by * sy + dy;
          if (x >= lp.w || y >= lp.h) continue;
          sz li = (sz)y * lp.w + x;
          lnz += lp.nz77[li];
          const short* lb = lp.coef + li * 64;
          lact += j_abssum63(lb);
          i32 lpix[64];
          j_idct(lb, lp.q, lpix);
          i32 dc8 = (i32)lb[0] * lp.q[0];
          if (sx <= 2 && sy <= 2) {  // (the divisions as shifts)
            const int hx = sx - 1, hy = sy - 1;
            for (int yy = 0; yy < 8; yy++)
              for (int xx = 0; xx < 8; xx++)
                px[((dy * 8 + yy) >> hy) * 8 + ((dx * 8 + xx) >> hx)] += q_clamp<i32>(lpix[yy * 8 + xx] + dc8, -32768, 32767);
          } else
            for (int yy = 0; yy < 8; yy++)
              for (int xx = 0; xx < 8; xx++)
                px[((dy * 8 + yy) / sy) * 8 + (dx * 8 + xx) / sx] += q_clamp<i32>(lpix[yy * 8 + xx] + dc8, -32768, 32767);
          cnt++;
        }
      if (cnt) {
        lnz /= cnt, lact /= cnt;
        const i32 div = sx * sy, sh = __builtin_ctz((u32)div);
        if (div & (div - 1))
          for (int k = 0; k < 64; k++) px[k] /= div;
        else  // (a power of 2: shifted, toward zero)
          for (int k = 0; k < 64; k++) px[k] = (px[k] + ((px[k] >> 31) & (div - 1))) >> sh;
        j_fdct(px, lc);
        has_px = true;
      }
      i64 own[4] = {};
      if (has_l)
        for (int j = 0; j < 4; j++) own[j] += P.cfl[rl][j];
      if (has_a)
        for (int j = 0; j < 4; j++) own[j] += P.cfl[ra][j];
      const i64* g = gcfl[ci];
      if (cs_v121_) {
        // (version 121) the blocks to the left and above three times,
        // above-left and above-right once, the plane's sums by 2^-8
        // (0.10 to 0.20 % on the tuning sets)
        for (int j = 0; j < 4; j++) own[j] *= 3;
        if (by > 0 && bx > 0)
          for (int j = 0; j < 4; j++) own[j] += P.cfl[P.ri(bx - 1, by - 1)][j];
        if (by > 0 && bx + 1 < w)
          for (int j = 0; j < 4; j++) own[j] += P.cfl[P.ri(bx + 1, by - 1)][j];
        cs1 = cfl_scale(own[0] + (g[0] >> 8), own[1] + (g[1] >> 8) + 1);
        cs2 = cfl_scale(own[2] + (g[2] >> 8), own[3] + (g[3] >> 8) + 1);
      }
      i64 a1 = cs_v121_ ? cs1 : cfl_scale(own[0] + g[0] / 8, own[1] + g[1] / 8 + 1);
      for (int n = 1; n < 64; n++) pc8[n] = j_cfl8(8 * lc[n] * a1, q[n], qm[n]);
      if (has_cc) {
        const short* cb = pl[1].coef + bi * 64;
        for (int n = 1; n < 64; n++) cc[n] = (i64)cb[n] * pl[1].q[n];
        i64 a2 = cs_v121_ ? cs2 : cfl_scale(own[2] + g[2] / 8, own[3] + g[3] / 8 + 1);
        for (int n = 1; n < 64; n++) pr8[n] = j_cfl8(8 * cc[n] * a2, q[n], qm[n]);
      }
    }
    const bool ac_on = P.ac_coded && !dead_ac && bx < P.ac_w && by < P.ac_h;
    const bool dc_on = P.dc_coded && !dead_dc && bx < P.dc_w && by < P.dc_h;
    // (version 87) whether the block is its candidate's whole: where it
    // is, its counts and values are the candidate's, not coded (all else,
    // the fits, the errors, the match model's keys, as they are coded)
    mtkv_ = ENC && P.prev ? P.prev + (P.prow ? (sz)bx : bi) * 64 : nullptr;
    if (kbr_ && kb_flag(cur, bx, w, ac_on && dc_on, P.prev + (P.prow ? (sz)bx : bi) * 64))
      ;
    else if (mth_)
      mt_bflag(cur, bx, by, w, ac_on && dc_on);
    else
      mtcp_ = false;
    const u32 nz_a = !has_a ? 0 : !top ? P.nz77[bi - w] : P.tnz[bx];
    const u32 nz_l = !has_l ? 0 : !lft ? P.nz77[bi - 1] : P.lnz[by];
    // version 8: the kept part's block in this place, and the fits that
    // take it
    const bool tm = P.prev;
    const short* pv = tm ? P.prev + (P.prow ? (sz)bx : bi) * 64 : zero;
    const jfeats* LSF = tm ? tlsf : lsf;
    jols* LS = tm ? tls : ls;
    const jfeats* ELSF = tm ? telsf : elsf;
    jols* ELS = tm ? tels : els;
    const short* blk5[6] = {a, l, al, ar, zero, tm ? pv : nullptr};
    alignas(32) i32 T[12 * 64];  // the fits' inputs (j_ls_table(), dp_fill(), version 121's)
    alignas(32) i32 At[64];      // T's source 0 transposed (j_ls_x())
    j_ls_table(T, blk5, q, lc, cc);
    j_ls_tr0(T, At);
    if (cs_v121_ && !luma)
      for (int k = 0; k < 64; k++) T[11 * 64 + k] = j_sat16((lc[k] * cs1) >> 16);
    const bool dpo = dp_v120_ && dp_fill(P, bx, by, has_a ? a : nullptr, has_l ? l : nullptr, has_al ? al : nullptr, has_ar ? ar : nullptr, dl_v122_ && has_px ? px : nullptr, T + 9 * 64);
    // each interior fit's inputs, put in its x for the count (this
    // block's zero in T until the values) and its sum of their products
    // kept: for its value, its weights the same until its update, the
    // inputs of this block's values put in x and their products added to
    // the sum (the same sum and x as predict() of them all; a fit's x is
    // read by its update() alone). Version 129: the first nfit fits' for
    // the count, the others' where their values are coded (most blocks'
    // last nonzero comes before), their inputs from this block's but
    // zeros: the same sums
    i64 snb[49];
    const int nfit = np_v129_ ? kNpr129 : 49;

    // ---- 1. the 7x7 count
    u32 nz77 = 0;
    if (ac_on) {
      cstage(STG_NZ);
      u32 pred = has_a && has_l ? (nz_a + nz_l + 1) / 2 : has_a ? nz_a : has_l ? nz_l : lnz;
      if (tm) {  // the kept block's count
        pred = 0;
        for (int j = 0; j < 49; j++) pred += pv[jz.inter[j]] != 0;
      }
      u32 nz_al = !has_al ? 0 : !top ? (!lft ? P.nz77[bi - w - 1] : P.lnz[by - 1]) : !lft ? P.tnz[bx - 1] : P.tlnz;
      u32 nz_ar = !has_ar ? 0 : !rgt ? (!top ? P.nz77[bi - w + 1] : P.tnz[bx + 1]) : P.trnz;
      // how many the fits expect nonzero, from the neighbours alone (their
      // sums kept for the values: snb)
      u32 npr = 0, spr = 0;
      for (int j = 0; j < nfit; j++) {
        int lsi = ucls * 49 + j, n = jz.inter[j];
        j_ls_x(LSF[lsi], T, At + n % 8 * 8, T + 64 + n / 8 * 8, LS[lsi].x);
        const i64 s = snb[j] = LS[lsi].dot(LS[lsi].x);
        u64 pr64 = j_div(q_abs64(s) * 8 >> 16, (u32)q[n], qm[n]);
        u32 pr = pr64 > 1000000 ? 1000000 : (u32)pr64;
        npr += pr >= 8;
        spr += pr >> 3;
      }
      PJ_TR("N %u %u\n", npr, spr);
      u32 nzt = 0;
      if (ENC)
        for (int j = 0; j < 49; j++) nzt += cur[jz.inter[j]] != 0;
      H_nz_v D;
      D.pred = (int)pred;
      D.nza = (int)(nz_a < 31 ? nz_a : 31);
      D.nzl = (int)(nz_l < 31 ? nz_l : 31);
      D.lnz = (int)(lnz < 49 ? lnz : 49);
      D.lact = (int)q_mb(lact);
      D.cls = ucls;
      D.ha = has_a, D.hl = has_l, D.hb = has_a && has_l;
      D.nal = (int)nz_al, D.nar = (int)nz_ar;
      D.npr = (int)npr, D.spr = (int)q_mb(spr);
      if (P.l51 && !luma) {
        // (version 51) a chroma block's: the luma's coefficients at this
        // resolution, their magnitudes' sum rather than the co-located luma
        // blocks' activity, and the first chroma's count, or how many of
        // them are a step or more (j_l32() 32 or more)
        u32 k = 0;
        u64 s = 0;
        for (int j = 0; j < 49; j++) {
          const int m = jz.inter[j];
          const u64 v = q_abs64(j_l32(lc[m], (u32)q[m], qm[m]));
          k += v >= 32, s += v;
        }
        D.lact = (int)q_mb((u32)q_min<u64>(s >> 3, (u64)1 << 30));
        D.lnz = has_cc ? (int)pl[1].nz77[bi] : (int)k;
      }
      // (version 86) the candidate's count, and the flag whether it is
      // this one's (mt_bit()); (version 103) where the block is copied, its
      // own (it is the candidate's, or the kept block's, kb_flag())
      u32 mc = 0;
      mt_fin();
      if (const short* ms = mtcp_ ? cur : mtc_)
        for (int j = 0; j < 49; j++) mc += ms[jz.inter[j]] != 0;
      const int mx = mtc_ ? mt_cctx(bx, by, w) : 0;
      const bool mf = mtc_ && mc && mt_strong(mx) && !mtcp_;
      if (mtcp_ || (mf && mt_bit(mtf_[mx], ENC && nzt == mc)))
        nz77 = mc;
      else {
        // (version 147: by the candidate's count, a row and the hint)
        const int r = px_v147_ && pxt_ && mtc_ ? mtk_ * 50 + (int)mc : -1, hc = r >= 0 ? (int)mc : -1;
        if (ENC && pp_on_)
          pp_count(this->f_nz, PP_NZ, D, nzt, false, r, hc), nz77 = nzt;
        else {
          if (r >= 0) px_row(this->f_nz, (u32)r);
          nz77 = count(this->f_nz, D, 6, nzt, hc);
          this->f_nz.pxl = nullptr;
        }
      }
      if (nz77 > 49) nz77 = 49;
      if (mtc_ && !mf && !mtcp_) mt_learn(mtf_[mx], nz77 == mc);
      mt_res((i32)nz77, (i32)mc);
      mt_sym(ci, 64u << 16 | nz77, !mtc_ || mc != nz77);
    }

    // ---- 2. the interior
    const u32 act_a = has_a ? P.act[ra] : 0, act_l = has_l ? P.act[rl] : 0;
    const u64 mask_a = has_a ? P.mask[ra] : 0, mask_l = has_l ? P.mask[rl] : 0;
    u32 left = nz77, rem = 49, act = 0, run = 0, last_nz = 0;
    u32 hs = 0, vs = 0;  // the magnitudes so far right of the diagonal (u > v) and below it
    // version 41: this block's errors so far (4 |e8| each, as track's
    // target) and the errors expected of them, starting from a quarter of
    // the mean of the blocks above's and to the left's sums; an error
    // expected after them scaled by their ratio (j_loc_scale())
    const bool bsc = le;
    i64 bsa = 0, bsx = 0;
    if (bsc && (lea || lel)) {
      if (lea) bsa += lea->bs[0], bsx += lea->bs[1];
      if (lel) bsa += lel->bs[0], bsx += lel->bs[1];
      const int sh = lea && lel ? 3 : 2;
      bsa >>= sh, bsx >>= sh;
    }
    auto bs_add = [&](i32 e8, i32 x) {
      const u32 a = q_abs(e8);
      bsa += 4 * (i64)(a < (1u << 20) ? a : (1u << 20)), bsx += x;
    };
    // version 70: the block's surprise so far (sur), from those sums once
    // they are 512 at least: 1 below 13/16 of the errors expected, 2 below
    // twice, 3 more; 0 before. 0.04 % on the
    // tuning photographs
    auto sur_of = [&](i64 sa, i64 sx) {
      if (sa + sx < 512) return 0;
      const i64 r = 16 * sa / (sx + 1);
      return r < 13 ? 1 : r < 32 ? 2 : 3;
    };
    if (le) memset(le->in, 0, sizeof le->in);  // (those not coded: none)
    if (left) cstage(STG_AC);
    // a value's context, from the block's state before it (left, rem, act,
    // run, last_nz, hs, vs, bsa, bsx; this block's values before it in cur
    // and T):
    // its fit's prediction and errors, its variables and the families'
    // contexts (vmake())
    struct AcCtx {
      i32 pls, lsm, lsx, lse, pd8;
      H_ac_v D;
      jvx X[2];
    };
    auto actx = [&](int j, u32 left, u32 rem, u32 act, u32 run, u32 last_nz, u32 hs, u32 vs, i64 bsa, i64 bsx, AcCtx& o) __attribute__((always_inline)) {
      const int n = jz.inter[j];
      int u = n & 7, v = n >> 3;
      u32 k = jz.zz[n];
      i32 va = a[n], vl = l[n], vxl = al[n], vxr = ar[n];
      u32 wavg = ((2u * (q_abs(va) + q_abs(vl)) + q_abs(vxl) + q_abs(vxr)) * 4 + 3) / 6;
      i32 c1 = u > 1 ? cur[n - 1] : 0;
      i32 c8 = v > 1 ? cur[n - 8] : 0;
      i32 c9 = u > 1 && v > 1 ? cur[n - 9] : 0;
      i32 px = has_cc ? pr8[n] : pc8[n];
      int lsi = ucls * 49 + j;
      const jfeats& F = LSF[lsi];
      if (j >= nfit) {  // (version 129) its sum as the count's would be
        i32* const fx = LS[lsi].x;
        j_ls_x(F, T, At + n % 8 * 8, T + 64 + n / 8 * 8, fx);
        for (int i = F.o0; i < F.o0 + F.on; i++) fx[i] = 0;
        snb[j] = LS[lsi].dot(fx);
      }
      i32 pls = j_ls8m(LS[lsi].predict_part(snb[j], T, F.g, F.o0, F.on), q[n], qm[n]);
      // version 40: the fit's error the mean of the one tracked and the
      // blocks around's
      const i32 lsm = le ? j_loc_mean(lea ? lea->in[j] : 0, lel ? lel->in[j] : 0, leq ? leq->in[j] : 0, ler ? ler->in[j] : 0, ls_err[lsi]) : 0;
      const i32 lsx = le ? (ls_err[lsi] + lsm) / 2 : ls_err[lsi];
      const i32 lse = bsc ? j_loc_scale(lsx, bsa, bsx, 8) : lsx;
      u32 lsconf = q_mb((u32)(lse >> 5));
      if (lsconf > 7) lsconf = 7;
      i32 prev_c = j > 0 ? cur[jz.inter[j - 1]] : 0;
      u32 ta = (u32)__builtin_popcountll(mask_a >> k), tl = (u32)__builtin_popcountll(mask_l >> k);
      H_ac_v& D = o.D;
      D.j = j, D.kz = (int)(k >> 3 < 7 ? k >> 3 : 7), D.cls = ucls;
      D.left = (int)left, D.nz = (int)nz77, D.nzd = (int)(nz77 - left < 31 ? nz77 - left : 31);
      D.wavg = (int)q_mb(wavg), D.c1 = (int)q_mb(q_abs(c1)), D.c8 = (int)q_mb(q_abs(c8));
      D.s1 = q_clip(c1, 8) + 8, D.s8 = q_clip(c8, 8) + 8, D.s9 = q_clip(c9, 8) + 8;
      D.sa = q_clip(va, 8) + 8, D.sl = q_clip(vl, 8) + 8, D.sal = q_clip(vxl, 8) + 8;
      D.pls = (int)q_pb(pls), D.plr = q_clip(q_r8(pls), 15) + 16, D.lsc = (int)lsconf;
      D.act = (int)q_mb(act), D.run = (int)(run < 15 ? run : 15);
      D.lrem = luma ? (int)q_mb(rem) : 0, D.lrun = luma ? D.run : 0;
      D.xpx = luma ? 0 : (int)q_pb(px), D.xleft = luma ? 0 : (int)left;
      D.lta = luma ? (int)(ta < 7 ? ta : 7) : 0, D.ltl = luma ? (int)(tl < 7 ? tl : 7) : 0;
      D.lleft = luma ? (int)left : 0;
      D.xpc = luma ? 0 : (int)q_pb(pc8[n]), D.xpr = luma ? 0 : (int)q_pb(pr8[n]);
      if (P.l51 && !luma) {
        // (version 51) the luma's coefficient at this resolution, unscaled
        // (pc8 is scaled by the blocks around's fit, which may be about 0
        // where the luma still says where the detail is); the first
        // chroma's coefficient as it is
        D.xpx = j_l32b(lc[n], (u32)q[n], qm[n]);
        if (has_cc) D.xpr = (int)q_pb(8 * (i32)pl[1].coef[bi * 64 + n]);
      }
      D.aa = (int)q_mb(act_a), D.al = (int)q_mb(act_l);
      D.pc = q_clip(prev_c, 8) + 8, D.lnz = (int)q_mb(last_nz);
      D.nb = (int)q_mb(q_abs(va) + q_abs(vl)), D.cc = (int)q_mb(q_abs(c1) + q_abs(c8));
      D.sur = sur_of(bsa, bsx);
      // (version 68) the block's orientation so far (paq8px's texRatio,
      // as coefficients): the magnitudes on this position's side of the
      // diagonal more than twice the other side's 0, less than half 1,
      // else 2 (on the diagonal, or none yet, 2). 0.04 % on the tuning
      // photographs
      const u32 hv = u > v ? hs : vs, ov = u > v ? vs : hs;
      D.orb = u == v ? 2 : hv > 2 * ov ? 0 : ov > 2 * hv ? 1 : 2;
      if (tm) D.pc = q_clip(pv[n], 8) + 8;  // the kept block's value
      D.tm = tm;  // (version 78: the mixers' contexts by it)
      // (the distance contexts' prediction: a luma value's the neighbours'
      // mean magnitude, from version 44 the fit's; a chroma value's the
      // cross-component prediction)
      o.pd8 = !luma ? px : pls;
      o.pls = pls, o.lsm = lsm, o.lsx = lsx, o.lse = lse;
      vmake(this->v_ac, this->v_ah, 0, D, o.X);
    };
    // Compressing, each value's successor's context is made before the
    // value is coded, from the block's state after it (the value is cur's),
    // and its rows fetched; then taken as the successor's (where the value
    // coded is cur's: every input the same). (Decompressing, the value is
    // not known: 0, the guess, is wrong too often to gain)
    AcCtx ctx[2];
    int cx = 0;
    bool ahead = false;
    for (int j = 0; j < 49; j++) {
      int n = jz.inter[j];
      if (!left) {
        j_zero_bits(cur, jz.rest[j]);
        break;
      }
      AcCtx& c = ctx[cx];
      if (!ahead) actx(j, left, rem, act, run, last_nz, hs, vs, bsa, bsx, c);
      const i32 pls = c.pls, lsx = c.lsx;
      // (the successor's, the block's state after this value, sv)
      const i32 sv = cur[n];
      const u32 sleft = left - (sv != 0);
      ahead = false;
      if (ENC && j + 1 < 49 && sleft) {
        i64 sa = bsa, sx = bsx;
        if (bsc) {
          const u32 ae = q_abs(8 * sv - pls);
          sa += 4 * (i64)(ae < (1u << 20) ? ae : (1u << 20)), sx += lsx;
        }
        j_ls_set(T, n, sv, q[n]);
        const u32 sh = (n & 7) > (n >> 3) ? q_abs(sv) : 0, sw = (n & 7) < (n >> 3) ? q_abs(sv) : 0;
        actx(j + 1, sleft, rem - 1, sv ? act + q_abs(sv) : act, sv ? 0 : run + 1, sv ? q_abs(sv) : last_nz, hs + sh, vs + sw, sa, sx,
             ctx[cx ^ 1]);
        if (!(ENC && pp_on_)) vpre(this->v_ac, this->v_ah, 0, ctx[cx ^ 1].X);
        ahead = true;
      }
      PJ_TR("L %d %d\n", j, pls);
      const int lsi = ucls * 49 + j;
      const bool pq = ENC && pp_on_;
      if (vhon_ && !pq) this->v_ac.hf = this->v_ah.hf = vh(ci, n);
      i32 mcv = 0;  // (version 86: the candidate's, where the plane takes the match model)
      if (mth_) mt_fin(n), mcv = mtc_ ? mtc_[n] : 0, pq ? pp_mt(mcv) : mt_on(this->v_ac, this->v_ah, mcv);
      if (pq && vhon_) pp_hf(vh(ci, n), 0, q_abs((i32)cur[n]) < 255 ? q_abs((i32)cur[n]) : 255, false);
      i32 val = mtcp_ ? (i32)cur[n]
                : pq  ? (pp_value(this->v_ac, this->v_ah, 0, PP_AC, c.D, c.X, cur[n], left != rem, c.pd8, pls, pls, c.lse), (i32)cur[n])
                      : vpair_x(this->v_ac, this->v_ah, 0, c.D, c.X, cur[n], left != rem, c.pd8, pls, pls, c.lse);
      if (mth_) mt_res(val, mcv), mt_sym(ci, (u32)n << 16 | (u16)val, !mtc_ || val != mcv);
      if (pq)
        pp_vdone(mtcp_, STG_AC);
      else if (vhon_)
        jh_add(vh(ci, n), q_abs(val) < 255 ? q_abs(val) : 255);
      if (!pq) this->rco_->tc_syms[STG_AC]++;
      cur[n] = (short)val;
      j_ls_set(T, n, val, q[n]);
      LS[lsi].update(val * q[n]);
      j_track(ls_err[lsi], 8 * val - pls);
      if (le) le->in[j] = j_loc_keep(c.lsm, 8 * val - pls);
      if (bsc) bs_add(8 * val - pls, lsx);
      if (val) {
        left--, act += q_abs(val), run = 0, last_nz = q_abs(val);
        if ((n & 7) > (n >> 3)) hs += q_abs(val);
        else if ((n & 7) < (n >> 3)) vs += q_abs(val);
      } else
        run++;
      rem--;
      ahead = ahead && val == sv;
      if (ahead) cx ^= 1;
    }

    // ---- 3. the edges: the first row from the block above, the first
    // column from the block to the left
    u32 nze_total = 0;
    u8 eerr[14] = {};
    // version 68: the interior's extent along each edge (edge 0 the
    // columns, 1 the rows), the place of its farthest nonzero (0 none), in
    // the two rows or columns beside the edge (ex2) and in all of it (ex7)
    int ex2[2] = {0, 0}, ex7[2] = {0, 0};
    const u64 inz = j_nzbits(cur) & 0xFEFEFEFEFEFEFE00ull;  // the interior's nonzeros, bit v * 8 + u
    u64 x = inz >> 8;
    const u32 r12 = (u32)((x | x >> 8) & 0xFE);
    x |= x >> 32, x |= x >> 16, x |= x >> 8;
    const u32 rall = (u32)(x & 0xFE);
    const u64 c12 = inz & 0x0606060606060606ull;
    ex2[0] = r12 ? 31 - __builtin_clz(r12) : 0, ex7[0] = rall ? 31 - __builtin_clz(rall) : 0;
    ex2[1] = c12 ? (63 - __builtin_clzll(c12)) >> 3 : 0, ex7[1] = inz ? (63 - __builtin_clzll(inz)) >> 3 : 0;
    const int pcls = ci < 2 ? ci : 2;
    // the two edges' predictions and blends first, then their counts and
    // values (version 123's constraint ties edge 0's to edge 1's blends;
    // edge 1's predictions read none of edge 0's values)
    struct {
      i32 pr[8][8];
      i32 em[8][8];  // version 40: the blocks around's errors (j_loc_mean8())
      jblend bl[8];
      i32 eav[8];
      i32 er[8][8];  // (version 151) the errors they are blended by
      bool avail[8];
      u32 npred, spred;
    } eb[2];
    for (int edge = 0; edge < 2; edge++) {
      const bool has_n = edge == 0 ? has_a : has_l, has_s = edge == 0 ? has_l : has_a;
      const short* nb = edge == 0 ? a : l;
      const short* side = edge == 0 ? l : a;
      auto idx = [edge](int i) { return edge == 0 ? i : i * 8; };
      i32(&pr)[8][8] = eb[edge].pr;
      memset(pr, 0, sizeof pr);
      bool* const avail = eb[edge].avail;
      avail[0] = avail[1] = avail[2] = avail[7] = has_n, avail[3] = has_s, avail[4] = !luma, avail[5] = has_cc, avail[6] = has_n || has_s;
      // version 124: the directional prediction (source 9) where the
      // places a cross-component prediction takes are free: luma's and
      // Cb's sixth, luma's fifth the same by its coherence (source 10); Cr
      // in place of its second (the extrapolated continuity's)
      const bool dbl = dr_v124_ && dpo;
      if (dbl) {
        avail[has_cc ? 1 : 5] = true;
        if (luma) avail[4] = true;
      }
      jblend* const bl = eb[edge].bl;
      memset(bl, 0, sizeof eb[edge].bl);
      i32(&em)[8][8] = eb[edge].em;
      for (int k = 0; k < 8; k++) eb[edge].eav[k] = -avail[k];
      u32 &npred = eb[edge].npred, &spred = eb[edge].spred;
      npred = 0, spred = 0;
      i32 pe[3][8] = {};
      if (has_n) j_edge_pred(cur, nb, edge, q, qm, pe);
      for (int i = 1; i < 8; i++) {
        int n = idx(i);
        int ei = (ucls * 2 + edge) * 8 + i;
        i32 x[JF_PAD];
        // (edge 0: the above's column i and the left's first row; edge 1:
        // the left's row i and the above's first column)
        j_ls_x(ELSF[ei], T, edge ? T + 64 + i * 8 : At + i * 8, edge ? At : T + 64, x);
        i32 pls = j_ls8m(ELS[ei].predict(x), q[n], qm[n]);
        pr[i][0] = pe[0][i], pr[i][1] = pe[1][i], pr[i][2] = 8 * (i32)nb[n], pr[i][3] = 8 * (i32)side[n];
        pr[i][4] = pc8[n], pr[i][5] = pr8[n], pr[i][6] = pls, pr[i][7] = pe[2][i];  // (version 93: the eighth)
        if (dbl) {
          pr[i][has_cc ? 1 : 5] = j_t8(T[9 * 64 + n], q[n], qm[n]);
          if (luma) pr[i][4] = j_t8(T[10 * 64 + n], q[n], qm[n]);
        }
        const i32* eg = edge_err[(pcls * 2 + edge) * 8 + i];
        if (le) {  // version 40: each error the mean of the one tracked and the blocks around's
          i32 g[8], e[8];
          memcpy(g, eg, 8 * sizeof *g);
          loc8([edge, i](const JLocErr& b) { return b.ed[edge][i - 1]; }, g, em[i], e);
          bl[i] = j_blend4(pr[i], avail, e, 8);
          if (zon_) memcpy(eb[edge].er[i], e, sizeof e);
        } else {
          bl[i] = j_blend(pr[i], avail, eg, 8);
          if (zon_) memcpy(eb[edge].er[i], eg, 8 * sizeof *eg);
        }
        npred += q_abs(bl[i].p) >= 4;
        spred += q_abs(bl[i].p) >> 3;
        PJ_TR("E %d %d %d %d\n", edge, i, pls, bl[i].p);
      }
    }
    // version 123: the constraint across the corner, where there are both
    // neighbours
    const bool ccon = cc_v123_ && has_a && has_l && ac_on;
    jcorner jcc;
    if (ccon) jc_init(jcc, a, l, q, eb[0].bl, eb[1].bl, cc_rho[pcls]);
    for (int edge = 0; edge < 2; edge++) {
      const bool has_n = edge == 0 ? has_a : has_l, has_s = edge == 0 ? has_l : has_a;
      const short* nb = edge == 0 ? a : l;
      const short* side = edge == 0 ? l : a;
      auto idx = [edge](int i) { return edge == 0 ? i : i * 8; };
      const i32(&pr)[8][8] = eb[edge].pr;
      const bool* const avail = eb[edge].avail;
      jblend* const bl = eb[edge].bl;
      i32(&em)[8][8] = eb[edge].em;
      const i32* const eav = eb[edge].eav;
      u32 npred = eb[edge].npred, spred = eb[edge].spred;
      if (ccon) {  // (the count's: the edge's values all unknown)
        jc_count(jcc, edge, q, qm, bl);
        npred = 0, spred = 0;
        for (int i = 1; i < 8; i++) npred += q_abs(bl[i].p) >= 4, spred += q_abs(bl[i].p) >> 3;
      }
      u32 nb_cnt = 0;
      if (tm)  // the kept block's count
        for (int i = 1; i < 8; i++) nb_cnt += pv[idx(i)] != 0;
      else if (has_n)
        for (int i = 1; i < 8; i++) nb_cnt += nb[idx(i)] != 0;
      u32 cnt = 0;
      // (version 130) the edge's places coded one by one, each value with
      // its zero decision, rather than its count first and values while
      // nonzeros are left: where no candidate block gives the count (the
      // match model's). rexp[i]: of places i to 7, how many the count's
      // blends (all the edge unknown) expect nonzero, |p| a half step or
      // more; ed's left and cnt contexts then those of i + 1 to 7 and of i
      // to 7, each with the nonzeros so far. -0.5 % on large photographs
      mt_fin();
      const bool epl = (this->eb_v130_ || ep_cur_) && ac_on && !mtc_ && !mtcp_ && !mth_;
      u32 rexp[9];
      rexp[8] = 0;
      for (int i = 7; i >= 1; i--) rexp[i] = rexp[i + 1] + (q_abs(bl[i].p) >= 4);
      if (ac_on && !epl) {
        cstage(STG_NE);
        u32 ct = 0;
        if (ENC)
          for (int i = 1; i < 8; i++) ct += cur[idx(i)] != 0;
        H_ne_v D;
        D.edge = edge, D.cls = ucls, D.nz = (int)nz77, D.nbc = (int)nb_cnt, D.hn = has_n;
        D.npred = (int)npred, D.spred = (int)q_mb(spred), D.nzt = (int)nze_total, D.act = (int)q_mb(act);
        // (version 67) the nonzeros of the interior's row or column
        // beside the edge (PJA's r1), of the block to the side on this
        // edge (its first row or column: PJA's ec2), and a chroma edge's
        // of the other component on it: Cr's Cb's, Cb's the luma's at
        // this resolution of two steps or more (j_l32() 64; PJA's cntP,
        // cntY). 0.084 % on the tuning photographs
        u32 r1 = 0, sb = 0, xc = 0;
        for (int i = 1; i < 8; i++) r1 += cur[idx(i) + (edge == 0 ? 8 : 1)] != 0;
        if (has_s)
          for (int i = 1; i < 8; i++) sb += side[idx(i)] != 0;
        if (has_cc)
          for (int i = 1; i < 8; i++) xc += pl[1].coef[bi * 64 + idx(i)] != 0;
        else if (!luma)
          for (int i = 1; i < 8; i++) xc += q_abs64(j_l32(lc[idx(i)], (u32)q[idx(i)], qm[idx(i)])) >= 64;
        D.r1 = (int)r1, D.sbc = (int)sb, D.xcc = (int)xc;
        // (version 68) b's the interior's extent along the edge beside it
        // rather than r1, d's in all of it. 0.02 % on the tuning
        // photographs
        D.br = ex2[edge], D.ixl = ex7[edge];
        if (P.l51 && !luma) {
          // (version 51) a chroma edge's: the luma's coefficients on it at
          // this resolution, their magnitudes' sum, rather than the block's
          // activity so far
          u64 s = 0;
          for (int i = 1; i < 8; i++) s += q_abs64(j_l32(lc[idx(i)], (u32)q[idx(i)], qm[idx(i)]));
          D.act = (int)q_mb((u32)q_min<u64>(s >> 4, (u64)1 << 30));
        }
        // (version 86) the candidate's count on this edge, and the flag
        // where the block's symbols so far were all the candidate's
        u32 mc = 0;
        mt_fin();
        if (const short* ms = mtcp_ ? cur : mtc_)
          for (int i = 1; i < 8; i++) mc += ms[idx(i)] != 0;
        const int mx = mt_ectx(edge);
        const bool mm = mtc_ && !mtmiss_ && !mtcp_, mf = mm && mc && mt_strong(mx);
        // (version 147: the hint the candidate's count)
        const int hc = px_v147_ && pxt_ && mtc_ ? (int)mc : -1;
        if (mtcp_ || (mf && mt_bit(mtf_[mx], ENC && ct == mc)))
          cnt = mc;
        else if (ENC && pp_on_)
          pp_count(this->f_ne, PP_NE, D, ct, pxt_ && px_v144_, -1, hc), cnt = ct;
        else {
          if (pxt_ && px_v144_) px_take(this->f_ne, px_hash(1));
          cnt = count(this->f_ne, D, 3, ct, hc);
          this->f_ne.pxl = nullptr;
        }
        if (mm && !mf) mt_learn(mtf_[mx], cnt == mc);
        mt_res((i32)cnt, (i32)mc);
        mt_sym(ci, (u32)(65 + edge) << 16 | cnt, !mtc_ || mc != cnt);
      }
      u32 eleft = epl ? 8 : cnt, enz = 0;  // (epl: eleft never 0, enz the nonzeros so far)
      const u8* ea = has_a ? P.eerr[ra] : nullptr;
      const u8* el = has_l ? P.eerr[rl] : nullptr;
      if (eleft) cstage(STG_ED);
      // (version 66, luma: 4 |v1| + 2 |v2| + 1 of the two values before on
      // this edge, 0 at its first; PJA's prevB, the exponent's context with
      // its prediction's bucket as here, 0.06 % on the tuning photographs)
      u32 pv1 = 0, pv12 = 0;
      for (int i = 1; i < 8; i++) {
        int n = idx(i);
        if (!eleft) {
          cur[n] = 0;
          if (ccon) jc_known(jcc, edge * 7 + i - 1, 0, q);
          continue;
        }
        if (ccon) jc_adj(jcc, edge * 7 + i - 1, q, qm, bl[i]);
        i32 p1 = pr[i][0], p2 = pr[i][1], pn = pr[i][2], ps = pr[i][3];
        i32 px = has_cc ? pr[i][5] : pr[i][4];
        i32 pbl = bl[i].p, econf = bsc ? j_loc_scale(bl[i].e, bsa, bsx, 8) : bl[i].e;
        i32 vn = nb[n];
        i32 inner = edge == 0 ? cur[n + 8] : cur[n + 1];
        u32 conf = q_mb((u32)(econf >> 5));
        if (conf > 7) conf = 7;
        u32 lconf = q_mb((u32)(ea ? ea[edge * 7 + i - 1] : 0) + (u32)(el ? el[edge * 7 + i - 1] : 0));
        H_ed_v D;
        D.ei = edge * 7 + i - 1, D.edge = edge, D.cls = ucls;
        D.left = (int)eleft, D.cnt = (int)cnt;
        if (epl) D.left = (int)q_min<u32>(7, rexp[i + 1] + enz), D.cnt = (int)(rexp[i] + enz);
        // (version 68) this place against the interior's extent along the
        // edge beside it. 0.04 % on the tuning photographs
        D.e2d = q_clip(ex2[edge] - i, 3) + 3;
        D.sur = sur_of(bsa, bsx);
        D.pbl = (int)q_pb(pbl), D.pbr = q_clip(q_r8(pbl), 15) + 16, D.pbq = q_clip(pbl >> 2, 63) + 64;
        D.p1 = (int)q_pb(p1), D.p2 = (int)q_pb(p2), D.pn = (int)q_pb(pn), D.ps = (int)q_pb(ps);
        // (version 94) r2 the eighth prediction's (p3, pushed from 0) rather
        // than p2's; both 0 without the neighbour
        D.r1 = q_clip(q_r8(p1), 15) + 16, D.r2 = q_clip(q_r8(pr[i][7]), 15) + 16;
        D.conf = (int)conf, D.lconf = (int)lconf;
        D.inn = (int)q_mb(q_abs(inner)), D.sin = q_clip(inner, 8) + 8, D.svn = q_clip(vn, 8) + 8;
        D.nz = (int)nz77, D.act = (int)q_mb(act), D.an = (int)q_mb(edge == 0 ? act_a : act_l);
        D.lpbl = luma ? D.pbl : 0, D.lact = luma ? D.act : 0;
        if (luma) D.lact = (int)q_mb(pv12);
        D.xpx = luma ? 0 : (int)q_pb(px), D.xpbl = luma ? 0 : D.pbl;
        if (P.l51 && !luma) D.xpbl = j_l32b(lc[n], (u32)q[n], qm[n]);  // (version 51: the luma's coefficient, unscaled)
        if (tm) D.svn = q_clip(pv[n], 8) + 8;  // the kept block's value
        D.tm = tm;  // (version 78: the mixers' contexts by it)
        const i32 p6 = pr[i][6];
        // version 43: the centre a quarter of the way from the blend to
        // the fit's prediction, the error 4/5 of the blend's plus half
        // the two's difference (as the coder's scale 12/64 of that sum
        // rather than 15/64)
        const i32 mu = (p6 + 3 * pbl) / 4, ev = (i32)(((i64)econf * 2 + q_abs(p6 - pbl)) * 2 / 5);
        if (zon_) {
          memcpy(zq_.mu, pr[i], sizeof zq_.mu);
          zx_set(eb[edge].er[i], eav, econf, bl[i].e, this->v_ed.psn());
          if (!(ENC && pp_on_)) this->v_ed.zx = this->v_eh.zx = &zq_;  // (else the coding thread's)
        }
        const bool pq = ENC && pp_on_;
        if (vhon_ && !pq) this->v_ed.hf = this->v_eh.hf = vh(ci, n);
        i32 mcv = 0;
        if (mth_) mt_fin(n), mcv = mtc_ ? mtc_[n] : 0, pq ? pp_mt(mcv) : mt_on(this->v_ed, this->v_eh, mcv);
        if (pq && vhon_) pp_hf(vh(ci, n), 0, q_abs((i32)cur[n]) < 255 ? q_abs((i32)cur[n]) : 255, false);
        i32 val = mtcp_ ? (i32)cur[n]
                  : pq  ? (pp_value(this->v_ed, this->v_eh, 1, PP_ED, D, nullptr, cur[n], epl || eleft != (u32)(8 - i), p6, p6, mu, ev), (i32)cur[n])
                        : vpair(this->v_ed, this->v_eh, 1, D, cur[n], epl || eleft != (u32)(8 - i), p6, p6, mu, ev);
        if (mth_) mt_res(val, mcv), mt_sym(ci, (u32)n << 16 | (u16)val, !mtc_ || val != mcv);
        if (pq)
          pp_vdone(mtcp_, STG_ED);
        else if (vhon_)
          jh_add(vh(ci, n), q_abs(val) < 255 ? q_abs(val) : 255);
        pv12 = 4 * q_abs(val) + 2 * pv1 + 1, pv1 = q_abs(val);
        if (!pq) this->rco_->tc_syms[STG_ED]++;
        cur[n] = (short)val;
        if (val) eleft -= !epl, enz++, act += q_abs(val);
        if (bsc) bs_add(8 * val - pbl, bl[i].e);
        if (ccon) jc_known(jcc, edge * 7 + i - 1, val, q);
      }
      nze_total += epl ? enz : cnt;
      if (ccon && edge == 1) jc_noise(jcc, cc_rho[pcls]);
      for (int i = 1; i < 8; i++) {
        int n = idx(i);
        ELS[(ucls * 2 + edge) * 8 + i].update((i32)cur[n] * q[n]);
      }
      // the predictors' errors, and this block's
      i32(*errs)[8] = edge_err + (pcls * 2 + edge) * 8;
      for (int i = 1; i < 8; i++) {
        i32 v8 = 8 * (i32)cur[idx(i)];
        for (int j = 0; j < 8; j++)
          if (avail[j]) j_track(errs[i][j], v8 - pr[i][j]);
        if (le)
          j_loc_keep8(em[i], v8, pr[i], eav, le->ed[edge][i - 1]);
        u32 e = q_abs(v8 - bl[i].p) >> 3;
        eerr[edge * 7 + i - 1] = (u8)(e < 255 ? e : 255);
      }
    }

    // ---- 4. the DC, from the neighbours' boundary pixels and this block's AC
    i32 pix0[64];
    j_idct(cur, q, pix0);
    const i32 q0 = q[0];
    // (the kept block's DC: a seventh prediction, with errors of its own;
    // version 51, where there is no kept block and a block above or to the
    // left: the medians of the boundary pixels' estimates, a seventh and an
    // eighth)
    i32 dp[8] = {};  // (the eighth 0 but version 51's: j_loc_keep8())
    bool dav[8] = {};
    const bool dmed = P.l51 && !tm && (has_a || has_l);
    i32* const dcg = tm ? tdc_err[ucls] : dmed ? dc_err8[ucls] : dc_err[ucls];
    const int ndp = tm ? 7 : dmed ? 8 : 6;
    // version 40: each error the mean of the one tracked and the blocks
    // around's
    i32 dce[8], dcm[8];
    if (le) {
      i32 g[8] = {};
      memcpy(g, dcg, ndp * sizeof *g);
      loc8([](const JLocErr& b) { return b.dc; }, g, dcm, dce);
    } else
      memcpy(dce, dcg, ndp * sizeof *dce);
    if (tm) dp[6] = 8 * (i32)pv[0], dav[6] = true;
    // version 94: for the DC coder's contexts (D.d0, D.d1), dp[0] and
    // dp[1] again with each nonzero coefficient of the block's first
    // column (from above) or first row (from the left), and of the
    // neighbour's, pushed further from 0, a step in chroma, a quarter of
    // one in luma (pq quarters): a row's (a column's) sum of pixels
    // depends on those coefficients alone, the sum over x of JB(x, u)
    // being 0 but for u = 0 (8 JB(x, 0) = 23168). dg the pushes' sums,
    // above's in pg[0], to the left's in pg[1]: their gradient's (sg's
    // terms for a quarter step each) and (version 95) their plain
    // difference's (s0's terms for half a step each)
    i32 dpp[2] = {};
    const i64 pq = luma ? 1 : 4;  // (quarter steps)
    i64 pg[2][2] = {};
    auto dg = [&](const short* nb, int st, i64* g) {
      for (int k = 1; k < 8; k++) {
        const int n = nb[k * st], c = cur[k * st];
        const i64 sn = (n > 0) - (n < 0), sc = (c > 0) - (c < 0), qk = q[k * st];
        g[0] += qk * ((3 * (i64)JB(7, k) - JB(6, k)) * sn - (3 * (i64)JB(0, k) - JB(1, k)) * sc);
        g[1] += qk * ((i64)JB(7, k) * sn - (i64)JB(0, k) * sc);
      }
    };
    if (has_a) {
      const i16* ba = P.border[ra];
      i64 sg = 0, s0 = 0;
      for (int x = 0; x < 8; x++) {
        i64 a7 = ba[x], a6 = ba[8 + x], c0 = pix0[x], c1 = pix0[8 + x];
        sg += (3 * a7 - a6) - (3 * c0 - c1);
        s0 += a7 - c0;
      }
      dp[0] = (i32)(sg / (2 * (i64)q0)), dp[2] = (i32)(s0 / (i64)q0);
      dav[0] = dav[2] = true;
      dg(a, 8, pg[0]);
      dpp[0] = (i32)((sg * ((i64)1 << 25) + pq * 23168 * pg[0][0]) / ((i64)q0 << 26));
    }
    if (has_l) {
      const i16* bl = P.border[rl];
      i64 sg = 0, s0 = 0;
      for (int y = 0; y < 8; y++) {
        i64 l7 = bl[16 + y], l6 = bl[24 + y], c0 = pix0[y * 8], c1 = pix0[y * 8 + 1];
        sg += (3 * l7 - l6) - (3 * c0 - c1);
        s0 += l7 - c0;
      }
      dp[1] = (i32)(sg / (2 * (i64)q0)), dp[3] = (i32)(s0 / (i64)q0);
      dav[1] = dav[3] = true;
      dg(l, 1, pg[1]);
      dpp[1] = (i32)((sg * ((i64)1 << 25) + pq * 23168 * pg[1][0]) / ((i64)q0 << 26));
    }
    u32 iqr = 0;
    if (dmed) {
      // version 51: each boundary pixel's estimate of the DC (twice the
      // difference across the boundary: pd plain, gd of the values each
      // side extrapolates; above's 8, then left's 8); their medians in 1/8
      // steps (dp[2] and dp[0] are their means), and the plain ones'
      // interquartile range
      // (each within +-2^30)
      i32 pd[16], gd[16];
      int nd = 0;
      auto put = [&](i64 b7, i64 b6, i64 c0, i64 c1) {
        pd[nd] = (i32)q_clamp<i64>(2 * (b7 - c0), -((i64)1 << 30), (i64)1 << 30);
        gd[nd] = (i32)q_clamp<i64>((3 * b7 - b6) - (3 * c0 - c1), -((i64)1 << 30), (i64)1 << 30);
        nd++;
      };
      if (has_a) {
        const i16* ba = P.border[ra];
        for (int x = 0; x < 8; x++) put(ba[x], ba[8 + x], pix0[x], pix0[8 + x]);
      }
      if (has_l) {
        const i16* bl = P.border[rl];
        for (int y = 0; y < 8; y++) put(bl[16 + y], bl[24 + y], pix0[y * 8], pix0[y * 8 + 1]);
      }
      // (sorted in place; the mean of the middle two)
      auto med = [](i32* d, int n) -> i64 {
        if (n == 16)
          j_sortn<16>(d);
        else
          j_sortn<8>(d);
        return ((i64)d[n / 2 - 1] + d[n / 2]) / 2;
      };
      dp[6] = (i32)q_clamp<i64>(4 * med(pd, nd) / q0, -10000000, 10000000);
      dp[7] = (i32)q_clamp<i64>(4 * med(gd, nd) / q0, -10000000, 10000000);
      dav[6] = dav[7] = true;
      iqr = (u32)q_min<i64>(4 * ((i64)pd[nd - 1 - nd / 4] - pd[nd / 4]) / q0, (i64)1 << 30);
    }
    if (has_a || has_l) {
      i32 da = a[0], dl = l[0], dal = al[0], d;
      if (has_al) {
        i32 mx = da > dl ? da : dl, mn = da < dl ? da : dl;
        d = q_clamp<i32>(da + dl - dal, mn, mx);
      } else
        d = has_a ? da : dl;
      dp[4] = 8 * d, dav[4] = true;
      i32 b0 = j_blend(dp, dav, dce, 5).p;
      i32 x[32] = {dav[0] ? dp[0] : b0,
                   dav[1] ? dp[1] : b0,
                   dav[2] ? dp[2] : b0,
                   dav[3] ? dp[3] : b0,
                   dp[4],
                   has_a ? 8 * (i32)a[0] : b0,
                   has_l ? 8 * (i32)l[0] : b0,
                   has_al ? 8 * (i32)al[0] : b0,
                   has_ar ? 8 * (i32)ar[0] : b0,
                   64};
      for (int i = 0; i < 10; i++) x[i] = j_sat16(x[i]);
      if (tm)
        x[10] = j_sat16(8 * (i32)pv[0]);
      else if (dmed) {
        // version 51: the two medians; a chroma block's co-located luma's DC
        // less the blocks above's and to the left's (of this part), in this
        // plane's 1/8 steps, and the first chroma's likewise
        x[10] = j_sat16(dp[6]), x[11] = j_sat16(dp[7]);
        if (!luma) {
          const JPlane& lp = pl[0];
          auto ldc = [&](int cx, int cy) -> i64 {
            i64 s = 0, k = 0;
            for (int dy = 0; dy < sy; dy++)
              for (int dx = 0; dx < sx; dx++) {
                const int xx = cx * sx + dx, yy = cy * sy + dy;
                if (xx < 0 || yy < 0 || xx >= lp.w || yy >= lp.h) continue;
                s += (i64)lp.coef[((sz)yy * lp.w + xx) * 64] * lp.q[0], k++;
              }
            return k ? s / k : 0;
          };
          const i64 lcur = ldc(bx, by);
          const i64 lda = has_a && !top ? 8 * (lcur - ldc(bx, by - 1)) / q0 : 0, ldl = has_l && !lft ? 8 * (lcur - ldc(bx - 1, by)) / q0 : 0;
          x[12] = j_sat16(lda), x[13] = j_sat16(ldl);
          // (version 121) the same by the luma's scale of the blocks around
          // (unsaturated), chroma's inputs 21 and 22
          if (cs_v121_) x[21] = j_sat16((lda * cs1) >> 16), x[22] = j_sat16((ldl * cs1) >> 16);
        }
        if (has_cc) {
          const JPlane& cp = pl[1];
          const i64 ccur = (i64)cp.coef[bi * 64] * cp.q[0];
          x[14] = has_a && !top ? j_sat16(8 * (ccur - (i64)cp.coef[(bi - w) * 64] * cp.q[0]) / q0) : 0;
          x[15] = has_l && !lft ? j_sat16(8 * (ccur - (i64)cp.coef[(bi - 1) * 64] * cp.q[0]) / q0) : 0;
          // (version 121) the same by the first chroma's scale, inputs 23
          // and 24. With 21 and 22, 0.014 to 0.026 % smaller over the
          // tuning, validation and test sets
          if (cs_v121_) x[23] = j_sat16(((i64)x[14] * cs2) >> 16), x[24] = j_sat16(((i64)x[15] * cs2) >> 16);
        }
        // version 95: the pushes' terms of a whole step, in 1/8 steps,
        // the gradients' above and to the left, then the plain
        // differences' (luma's inputs 12 to 15, chroma's 16 to 19): the
        // fit weighs the push. Over the 27 tuning photographs, the 19
        // validation ones and the 28 frames of a video game, 0.02, 0.02
        // and 0.05 % smaller
        i32* const xp = x + (luma ? 12 : 16);
        xp[0] = has_a ? j_sat16((23168 * pg[0][0]) / ((i64)q0 << 24)) : 0;
        xp[1] = has_l ? j_sat16((23168 * pg[1][0]) / ((i64)q0 << 24)) : 0;
        xp[2] = has_a ? j_sat16((23168 * pg[0][1]) / ((i64)q0 << 23)) : 0;
        xp[3] = has_l ? j_sat16((23168 * pg[1][1]) / ((i64)q0 << 23)) : 0;
        // version 120: the directional prediction's DC, in 1/8 steps (the
        // blend's without it), luma's input 16, chroma's 20. 0.009, 0.007
        // and 0.02 % smaller over the tuning, validation and test sets
        if (dp_v120_) xp[4] = dpo ? j_sat16(8 * (i64)T[9 * 64] / q0) : b0;
      }
      i64 s = (tm ? tdls : dls)[ucls].predict(x);
      dp[5] = (i32)q_clamp<i64>((s + 32768) >> 16, -10000000, 10000000);
      dav[5] = true;
    }
    // version 141: a luma block's DC predictions held inside the range its
    // AC leaves the pixels. With the DC D (in q0's steps), the block's
    // pixels are 2^(P-1) + (pix0[k] + D q0) / 8, inside 0 to 2^P - 1 before
    // the encoder's quantization: D q0 from -top8 - min(pix0) to top8 - 8 -
    // max(pix0). The AC's quantization lets the pixels ring past it (a
    // clipped highlight's edge), so a margin of 1 + q0 pixels. Of the 55
    // validation and komla's test images' 294,233 luma DCs, 15,532 lie past
    // the range without the margin, and 15,138 predictions did. 0.012 %
    // smaller over 82 photographs; chroma's left alone (1 of 256,228 DCs
    // past the range)
    if (luma && dc_v141_) {
      i32 pmx = pix0[0], pmn = pix0[0];
      for (int k = 1; k < 64; k++) pmx = q_max<i32>(pmx, pix0[k]), pmn = q_min<i32>(pmn, pix0[k]);
      const i64 top8 = (i64)8 << (this->ji_prec - 1), mg = 8 + 8 * (i64)q0;
      const i64 lo8 = 8 * (-top8 - pmn - mg), hi8 = 8 * (top8 - 8 - pmx + mg);
      for (int j = 0; j < ndp; j++)
        if (dav[j]) {
          const i64 t = (i64)dp[j] * q0;
          if (t < lo8) dp[j] = (i32)q_clamp<i64>(lo8 / q0, -10000000, 10000000);
          else if (t > hi8) dp[j] = (i32)q_clamp<i64>(hi8 / q0, -10000000, 10000000);
        }
    }
    jblend pe = j_blend4(dp, dav, dce, ndp);
    const i32 pdc = pe.p, econf = bsc ? j_loc_scale(pe.e, bsa, bsx, 4) : pe.e;
    PJ_TR("D %d\n", pdc);
    const i32 pred_dc = q_clamp<i32>(q_r8(pdc), -32768, 32767);
    i32 mx = INT32_MIN, mn = INT32_MAX;
    for (int j = 0; j < 4; j++)
      if (dav[j]) mx = dp[j] > mx ? dp[j] : mx, mn = dp[j] < mn ? dp[j] : mn;
    // (version 51: the boundary estimates' interquartile range)
    const u32 spread = dmed ? iqr >> 3 : mx >= mn ? (u32)((i64)mx - mn) >> 3 : 0;
    i32 dcv;
    if (dc_on) {
      cstage(STG_DC);
      i32 rsa = has_a ? P.dcres[ra] : 0, rsl = has_l ? P.dcres[rl] : 0;
      u32 ctxr = q_mb(q_abs(rsa) + q_abs(rsl));
      u32 conf = q_mb((u32)(econf >> 5));
      u32 navail = 0;
      for (int j = 0; j < 6; j++) navail += dav[j];
      H_dc_v D;
      D.cls = ucls, D.spread = (int)q_mb(spread), D.conf = (int)conf, D.nav = (int)(navail < 3 ? navail : 3);
      D.ctxr = (int)ctxr, D.sra = q_clip(rsa, 8) + 8, D.srl = q_clip(rsl, 8) + 8;
      D.nz = (int)nz77, D.nze = (int)nze_total, D.act = (int)q_mb(act), D.xlact = luma ? 0 : (int)q_mb(lact);
      D.frac = pdc - 8 * pred_dc + 4;
      D.d0 = q_clip(q_r8(dpp[0]) - pred_dc, 15) + 16, D.d1 = q_clip(q_r8(dpp[1]) - pred_dc, 15) + 16;
      D.d2 = q_clip(q_r8(dp[2]) - pred_dc, 15) + 16, D.d3 = q_clip(q_r8(dp[3]) - pred_dc, 15) + 16;
      D.d4 = q_clip(q_r8(dp[4]) - pred_dc, 15) + 16;
      D.aal = (int)q_mb(act_a + act_l);
      D.sur = sur_of(bsa, bsx);
      D.tm = tm;  // (version 78: the mixers' contexts by it, a kept part's plane)
      // version 69: which side of the prediction the DCs above, to the
      // left, above left and above right are: 1 below by more than z, 2
      // above, 3 neither, 0 no block (z half a step, or the spread's)
      const i32 zs = 8 * q_max<i32>(1, (i32)(spread >> 3));
      auto sd = [&](bool h, i32 d, i32 z) { const i32 e = 8 * d - pdc; return !h ? 0 : e > z ? 2 : e < -z ? 1 : 3; };
      D.gla = sd(has_a, a[0], 4) * 4 + sd(has_l, l[0], 4);
      D.gl2 = sd(has_a, a[0], zs) * 4 + sd(has_l, l[0], zs);
      D.gd2 = sd(has_al, al[0], zs) * 4 + sd(has_ar, ar[0], zs);
      i32 p8 = pdc - 8 * pred_dc;
      // (version 43: the centre the fit's prediction, where there is one)
      const i32 mu = dav[5] ? dp[5] - 8 * pred_dc : p8;
      if (zon_) {
        i32 av[8] = {};
        for (int j = 0; j < 8; j++) zq_.mu[j] = q_clamp<i32>(dp[j] - 8 * pred_dc, -(1 << 24), 1 << 24);
        for (int j = 0; j < ndp; j++) av[j] = -dav[j];
        zx_set(dce, av, econf, pe.e, this->v_dc.psn());
        if (!(ENC && pp_on_)) this->v_dc.zx = this->v_dh.zx = &zq_;  // (else the coding thread's)
      }
      const bool pq = ENC && pp_on_;
      if (vhon_ && !pq) {
        this->v_dc.hf = this->v_dh.hf = vd(ci);
        this->v_dc.hpc = this->v_dh.hpc = pred_dc;
      }
      if (mth_) {
        mt_fin();
        const i32 mcv = mtc_ ? (i32)mtc_[0] - pred_dc : 0;
        pq ? pp_mt(mcv) : mt_on(this->v_dc, this->v_dh, mcv);
      }
      if (pq && vhon_) pp_hf(vd(ci), pred_dc, jd_bin(cur[0]), true);
      i32 r = mtcp_ ? (i32)cur[0] - pred_dc
              : pq  ? (pp_value(this->v_dc, this->v_dh, 2, PP_DC, D, nullptr, (i32)cur[0] - pred_dc, true, p8, p8, mu, econf), (i32)cur[0] - pred_dc)
                    : vpair(this->v_dc, this->v_dh, 2, D, (i32)cur[0] - pred_dc, true, p8, p8, mu, econf);
      if (!pq) this->rco_->tc_syms[STG_DC]++;
      i32 v = pred_dc + r;
      if (pq)
        pp_vdone(mtcp_, STG_DC);
      else if (vhon_)
        jh_addb<JD_B>(vd(ci), jd_bin(v));
      P.dcres[rc] = (i16)q_clamp<i32>(r, -32767, 32767);
      i32 v8 = 8 * v;
      for (int j = 0; j < ndp; j++)
        if (dav[j]) j_track(dcg[j], v8 - dp[j]);
      if (le) {
        i32 av[8] = {};
        for (int j = 0; j < ndp; j++) av[j] = -dav[j];
        j_loc_keep8(dcm, v8, dp, av, le->dc);
      }
      if (dav[5]) (tm ? tdls : dls)[ucls].update(v8);
      dcv = v;
    } else {
      P.dcres[rc] = 0;
      if (le) memset(le->dc, 0, sizeof le->dc);
      dcv = cur[0];
    }
    cur[0] = (short)dcv;
    if (bsc) le->bs[0] = bsa, le->bs[1] = bsx;

    // ---- what later blocks read
    P.nz77[bi] = (u8)nz77;
    memcpy(P.eerr[rc], eerr, 14);
    i32 dc8 = dcv * q0;
    if (dp_v120_) {
      i16* own = P.dpx[rc];
      for (int k = 0; k < 64; k++) own[k] = (i16)q_clamp<i32>(pix0[k] + dc8, -32768, 32767);
      P.dpt[rc] = cur;
    }
    i16* bd = P.border[rc];
    for (int i = 0; i < 8; i++) {
      bd[i] = (i16)q_clamp<i32>(pix0[56 + i] + dc8, -32768, 32767);
      bd[8 + i] = (i16)q_clamp<i32>(pix0[48 + i] + dc8, -32768, 32767);
      bd[16 + i] = (i16)q_clamp<i32>(pix0[i * 8 + 7] + dc8, -32768, 32767);
      bd[24 + i] = (i16)q_clamp<i32>(pix0[i * 8 + 6] + dc8, -32768, 32767);
    }
    const u64 mask = j_nzbits_zz(cur);
    P.mask[rc] = mask;
    P.act[rc] = (u16)(act < 65535 ? act : 65535);
    if (!luma) {
      // this block's share of later blocks' scales
      i64 sums[4] = {};
      for (int n = 1; n < 64; n++) {
        i64 c = (i64)cur[n] * q[n];
        sums[0] += (c * lc[n]) >> 4;
        sums[1] += (lc[n] * lc[n]) >> 4;
        sums[2] += (c * cc[n]) >> 4;
        sums[3] += (cc[n] * cc[n]) >> 4;
      }
      for (int j = 0; j < 4; j++) P.cfl[rc][j] = sums[j], gcfl[ci][j] += sums[j] - (gcfl[ci][j] >> 4);
    }
  }

  // (version 18) whether a near-lossless JPEG-LS image's run goes on (b 0)
  // in context k: coded, learnt
  int ls_bit(const int* k, int ws, int b) {
    i32 st[2 * kLsT + 1];
    for (int t = 0; t < kLsT; t++) st[2 * t] = jv_stretch(lsr_c[t][k[t]][0]), st[2 * t + 1] = jv_stretch(lsr_c[t][k[t]][1]);
    st[2 * kLsT] = 256;
    i32* w = lsr_w[ws];
    i64 dot = 0;
    for (int j = 0; j <= 2 * kLsT; j++) dot += (i64)w[j] * st[j];
    const u32 p1 = q_clamp<u32>(jv_squash((i32)(dot >> 16)), 32, 65504);
    const u32 f = q_clamp<u32>((65536 - p1) >> 1, 64, 32704);
    uint bb = (uint)b;
    if (!f_DEC && this->tc_verbose) {
      const u32 p12 = f >> 3;
      this->tc_bits[STG_LS] += pj_cost12[b ? 4096 - p12 : p12];
    }
    this->rc_Process(f, bb);
    const i32 err = (bb ? 65536 : 0) - (i32)p1;
    for (int j = 0; j <= 2 * kLsT; j++) w[j] += (i32)(((i64)st[j] * err) >> 17);
    for (int t = 0; t < kLsT; t++) {
      u16* c = lsr_c[t][k[t]];
      if (bb)
        c[0] = (u16)(c[0] + ((65535 - c[0]) >> 5)), c[1] = (u16)(c[1] + ((65535 - c[1]) >> 8));
      else
        c[0] = (u16)(c[0] - (c[0] >> 5)), c[1] = (u16)(c[1] - (c[1] >> 8));
    }
    return (int)bb;
  }

  // a lossless image: the components coded together when they have one
  // size and one point transform (code_ll_group()), else one by one
  template <class JI>
  void code_ll(const JI& ji, short** pl) {
    this->vll_map();
    if (!ll_on) {
      for (int k = 0; k < LL_NK; k++) {
        lfit[k].Init(LL_NF + LL_NX, LL_FD, LL_FD2B);
        lsfit[0][k].Init(0, LL_SFD, LL_SFD2, LL_SFS);  // (its size at its first use)
        for (int j = 0; j < LL_NP + LL_ND + LL_NPX; j++) ll_err[k][j] = 256;
        for (int j = 0; j < 16; j++) ll_nl[k][j] = 256;
      }
      memset(ll_bc, 0, sizeof ll_bc), memset(ll_sg, 0, sizeof ll_sg);
      for (auto& a : ll_cw)
        for (auto& b : a) b[0] = b[1] = (i64)1 << 16;  // (the whole way)
      ll_on = true;
    }
    u64 total = 0;
    int cs[4], n = 0;
    for (int c = 0; c < ji.nc; c++)
      if (ji.ll_coded[c]) total += (u64)ji.bw[c] * ji.bh[c], cs[n++] = c;
    if (pg_ && pg_->first()) pg_->image(total, ENC ? total : 0);
    if (ENC && pg_) pgo_ = pg_out();
    pg_own_ = true;  // (coded by this state, through the run's coder)
    int b = 64 - __builtin_clzll(total ? total : 1);
    b = b < PJ_CAPMIN ? PJ_CAPMIN : b > 16 ? 16 : b;
    if (b > lcapb) lcapb = b, this->v_ls.cap(b);
    bool one = true;
    for (int i = 1; i < n; i++)
      one = one && ji.bw[cs[i]] == ji.bw[cs[0]] && ji.bh[cs[i]] == ji.bh[cs[0]] && ji.llpt[cs[i]] == ji.llpt[cs[0]];
    // (version 11) the image kept, where it has this one's planes: its
    // samples context if ctl(kCtlTmp) 1
    short** K = nullptr;
    bool can = lk_nc == ji.nc;
    for (int c = 0; c < ji.nc && can; c++) can = lk_w[c] == ji.pw[c] && lk_h[c] == ji.ph[c];
    if (can) {
      int on = ENC ? ll_tmp_pick(ji, pl) : 0;
      on = (int)this->ctl(kCtlTmp, on);
      if (on < 0 || on > 1) err_raise("corrupt stream: a lossless image's context flag %d", on);
      if (on) {
        if (!ltm_on) {
          for (int k = 0; k < LL_NK; k++) {
            tlfit[k].Init(LL_NF + LL_NFT + LL_NX, LL_FD, LL_FD2B);
            lsfit[1][k].Init(0, LL_SFD, LL_SFD2, LL_SFS);
            for (int j = 0; j < LL_NP + LL_NPT + LL_ND + LL_NPX; j++) tll_err[k][j] = 256;
            for (int j = 0; j < 16; j++) tll_nl[k][j] = 256;
          }
          ltm_on = true;
        }
        K = lk;
      }
    }
    short** K2 = nullptr;
    if (LL_T2 && K && lk2_nc == ji.nc) {
      bool can = true;
      for (int c = 0; c < ji.nc && can; c++) can = lk2_w[c] == ji.pw[c] && lk2_h[c] == ji.ph[c];
      if (can) K2 = lk2;
    }
    // (version 105) an offset added to the coded samples modulo 2^16 while
    // they are coded (ll_off()): a damaged image's, whose samples after the
    // damage are off by what its decoder misread in a row's first sample
    // (each row's first sample predicted from the one above), those of its
    // dark places wrapped past 0 to 2^16 (versions 100 to 104 none,
    // ll_v105_)
    u32 off = 0;
    if (!ji.lsnear && n && ll_v105_) {
      off = ENC ? ll_off(ji, pl, cs, n, llo_bits) : 0;
      off = (u32)this->ctl(kCtlLlOff, off);
      if (off > 0xFFFF) err_raise("corrupt stream: a lossless image's offset %u", off);
      if (ENC && off) ll_add(ji, pl, cs, n, off);
    }
    llo_off = off;
    // (version 107) a map of the values the coded samples take, where they
    // take few of their range's (ll_vmap()): the samples coded as their
    // values' indices in it, the kept images' samples as context as the
    // index of the greatest value in it at or below theirs (copies). Not
    // with an offset
    Buf<u16> vmap;
    vmap.Init();
    u32 nmap = 0;
    short* km[2][4] = {};
    if (!ji.lsnear && n && !off && ll_v107_) {
      nmap = ENC ? ll_vmap(ji, pl, cs, n, vmap) : 0;
      nmap = (u32)this->ctl(kCtlLlMap, nmap);
      if (nmap > 0x10000) err_raise("corrupt stream: a lossless image's map of %u values", nmap);
      if (nmap) ll_vmap_code(ji, pl, cs, n, vmap, nmap);
      if (nmap && K) {
        Buf<u16> rk;
        rk.Init();
        rk.resize(0x10000);
        for (u32 v = 0, k = 0; v < 0x10000; v++) {
          while (k + 1 < nmap && vmap[k + 1] <= v) k++;
          rk[v] = (u16)k;
        }
        for (int t = 0; t < 2; t++) {
          short** S = t ? K2 : K;
          if (!S) continue;
          for (int c = 0; c < ji.nc; c++) {
            const sz m = (sz)ji.pw[c] * ji.ph[c];
            km[t][c] = (short*)mem_alloc(m * sizeof(short));
            for (sz j = 0; j < m; j++) km[t][c][j] = (short)rk[(word)S[c][j]];
          }
        }
        rk.Quit();
        K = km[0];
        if (K2) K2 = km[1];
      }
    }
    if (one) {
      if (n) code_ll_group(ji, pl, cs, n, K, K2);
    } else
      for (int i = 0; i < n; i++) code_ll_group(ji, pl, cs + i, 1, K, K2);
    if (nmap)
      for (int i = 0; i < n; i++) {
        const int c = cs[i], w = ji.bw[c], h = ji.bh[c];
        for (int y = 0; y < h; y++) {
          word* r = (word*)pl[c] + (sz)y * ji.pw[c];
          for (int x = 0; x < w; x++) r[x] = r[x] < nmap ? vmap[r[x]] : r[x];
        }
      }
    for (auto& a : km)
      for (short* q : a)
        if (q) mem_free(q);
    vmap.Quit();
    if (off) ll_add(ji, pl, cs, n, 0x10000 - off);
    llo_off = 0, llo_bits = 0;
    pg_own_ = false;
    // (version 11) kept for the next, which has its frame
    if (ji.keep == 1) {
      for (int c = 0; c < lk2_nc; c++) mem_free(lk2[c]);
      lk2_nc = 0;
      if (LL_T2) {
        lk2_nc = lk_nc;
        for (int c = 0; c < lk_nc; c++) lk2[c] = lk[c], lk2_w[c] = lk_w[c], lk2_h[c] = lk_h[c];
      } else
        for (int c = 0; c < lk_nc; c++) mem_free(lk[c]);
      lk_nc = ji.nc;
      for (int c = 0; c < ji.nc; c++) {
        lk_w[c] = ji.pw[c], lk_h[c] = ji.ph[c];
        const sz m = (sz)ji.pw[c] * ji.ph[c];
        lk[c] = (short*)mem_alloc(m * sizeof(short));
        memcpy(lk[c], pl[c], m * sizeof(short));
      }
    }
  }

  // n components of one size, coded as one mosaic: a row of it the
  // components' rows interleaved sample by sample (a camera's raw row, when
  // its JPEG image holds the sensor's columns as components), in raster
  // order, read in rows of M samples (the mosaic's row, or a part of it:
  // ll_row()). Each sample's residual from the blend of LL_NP predictions
  // (eighths of a sample) by their tracked errors: the neighbours in its
  // component and gradients of them, the mosaic's neighbours (other
  // components'), and two least-squares fits (fast and slow) of the
  // neighbours' differences from the sample to the left in its component
  // and of the residuals around. The context variables in the units of a
  // 10-bit image's samples. A class (fits and errors) for each colour (the
  // place in the mosaic's period), row parity and half of the row: the
  // colours of a camera's mosaic, and Canon's slices. With K (version 11:
  // the planes of the image kept, which has this one's frame) its samples
  // around the sample's place are inputs of the fits too, and four more
  // predictions (fits and errors of their own)
  template <class JI>
  void code_ll_group(const JI& ji, short** pl, const int* cs, const int n, short** K, short** K2) {
    const int w = ji.bw[cs[0]], h0 = ji.bh[cs[0]], pt = ji.llpt[cs[0]];
    const int M0 = w * n, PAD = kLlPad;
    const u64 T = (u64)M0 * (u64)h0;  // the samples
    word* P[4];
    sz st[4];
    for (int i = 0; i < n; i++) P[i] = (word*)pl[cs[i]], st[i] = (sz)ji.pw[cs[i]];
    // (the compressor's: the rows of samples a cut image's scans reached,
    // those below them all one value, llo_off: what its looks over the
    // samples below need not read)
    int hr = 0;
    for (int i = 0; ENC && i < n; i++) hr = Max(hr, Min(ji.ll_rows(cs[i]), h0));
    // the mosaic's period per: how far along a row the next sample of the
    // same colour is (n, or 2 where a camera's mosaic is one component, or
    // four); the compressor's choice (ll_period()), coded
    // (version 18: a near-lossless JPEG-LS image's period n, its rows the
    // mosaic's, no zero bits, none of them coded: code_ll_group()'s T.87
    // state takes the samples in the scan's order)
    const bool nr = ji.lsnear;
    // (a line interleaved one: each row the components' lines one after
    // another, T.87's order, period 1; pln)
    const bool pln = nr && ji.lsilv[cs[0]] == 1;
    int per = pln ? 1 : n;
    if (!nr) {
      per = ENC ? ll_period(P, st, n, w, hr) : 0;
      per = (int)this->ctl(kCtlLlPer, per - 1) + 1;
    }
    if (per < 1 || per > 4 || per > M0) err_raise("corrupt stream: a lossless image's period of %d", per);
    // the row the samples are read in: M of them (the mosaic's row M0, or
    // a part of it where a row of the image holds several of the sensor's:
    // Canon's slices); the compressor's choice (ll_row()), coded as M0 less
    // it. The samples stay in their order
    int M = M0;
    if (!nr) {
      M = ENC ? ll_row(P, st, n, w, h0, per, (u64)M0 * (u64)hr) : 0;
      M = M0 - (int)this->ctl(kCtlLlRow, M0 - M);
    }
    if (M < per || M > M0 || 4 * M < M0 || M % n)
      err_raise("corrupt stream: a lossless image read in rows of %d samples", M);
    const int h = (int)((T + (u64)M - 1) / (u64)M), RS = M + 2 * PAD;
    const int Xh = (M + 1) / 2;  // (LL_PAR)
    // a sample of the row's component and column (the mosaic's, or pln's)
#define LL_IX(X0) (pln ? (X0) / w : (X0) % n)
#define LL_XX(X0) (pln ? (X0) % w : (X0) / n)
    // the low bits zero in every sample (samples of fewer bits stored
    // shifted up), coded, and the samples coded without them; then the
    // bits they use (the highest set in any; a 14-bit camera's in a 16-bit
    // image), coded as the bits less those: the predictions' range and the
    // contexts' scale (a sample may still pass it: its value is coded whole)
    // (version 105: with an offset, of 16 bits, the highest bit the
    // compressor codes that of most samples, the others' values coded whole)
    const u32 ob = ENC ? ll_or(P, st, n, w, hr) | (hr < h0 ? llo_off : 0) : 0;
    const int prec = llo_off ? 16 : ji.prec;
    int tz = ob ? __builtin_ctz(ob) : 0;
    tz = tz < prec - pt - 1 ? tz : prec - pt - 1;
    tz = nr ? 0 : (int)this->ctl(kCtlLlZero, tz);
    if (tz < 0 || tz >= prec - pt) err_raise("corrupt stream: a lossless image's %d zero bits", tz);
    int bits = prec - pt - tz;
    if (LL_HB) {
      int hb = 32 - __builtin_clz((ob >> tz) | 1);
      if (llo_off && llo_bits - tz >= 1 && llo_bits - tz < hb) hb = llo_bits - tz;
      const int less = (int)this->ctl(kCtlLlBits, ENC ? (hb < bits ? bits - hb : 0) : 0);
      if (less < 0 || less >= bits) err_raise("corrupt stream: a lossless image's samples of %d bits", bits - less);
      bits -= less;
    }
    const int lsh = bits > 10 ? bits - 10 : 0;
    const i32 mid = 1 << (bits - 1), maxv = (1 << bits) - 1;
    // (version 106) a match model of the samples: a sample's neighbourhood
    // (W, N, NW, NE, WW, NN and its colour) hashed to the sample that last
    // had it (mmt's entry: the sample in 16 bits, 8 of a check of the hash,
    // 8 the times running it was the sample); where the check holds, that
    // sample the value coder's candidate (jv_fam's mcv), its state (mb) by
    // the entry's count and the run of candidates right (mmr)
    const bool mm_on = !nr && ll_v106_;
    Buf<u32> mmt;
    mmt.Init();
    int mmk = 0;
    u32 mmr = 0;
    if (mm_on) {
      mmk = 64 - __builtin_clzll(T | 1);
      mmk = mmk < LL_MMK0 ? LL_MMK0 : mmk > LL_MMK1 ? LL_MMK1 : mmk;
      mmt.resize((sz)1 << mmk);
      memset(mmt.data(), 0, mmt.size() * sizeof(u32));
    }
    // (version 82) the rows above the first and the samples left of each
    // row from earlier parts (LlEdge), or not: the compressor's choices
    // (ll_stitch_pick()), coded where a kept part has the part's form
    const bool st_on = ji.stitch && !nr && !pln && M == M0 && n == ji.nc;
    int da = 0, dl = 0;
    if (st_on && le_n) {
      bool any_a = false;
      for (int d = 1; d <= le_n && !any_a; d++) any_a = le_fits_a(d, n, per, M0);
      const bool any_l = le_fits_l(n, per, h0);
      if (ENC) ll_stitch_pick(P, st, n, per, M0, h0, (i64)mid << tz, any_a, any_l, da, dl);
      if (any_a) {
        const i64 t = this->ctl(kCtlLlA, da);
        if (t < 0 || t > le_n || (t && !le_fits_a((int)t, n, per, M0))) err_raise("corrupt stream: a lossless image continuing image %lld before it", (long long)t);
        da = (int)t;
      }
      if (any_l) {
        const i64 t = this->ctl(kCtlLlL, dl);
        if (t < 0 || t > 1) err_raise("corrupt stream: a lossless image continuing its left by %lld", (long long)t);
        dl = (int)t;
      }
    }
    auto st_cl = [tz, maxv](u16 v) -> i32 {
      const i32 s = (i32)(v >> tz);
      return s < maxv ? s : maxv;
    };
    // (version 18) a near-lossless JPEG-LS image: each sample one of the
    // values T.87's decoder can give it there, the lattice of steps of
    // Q = 2 NEAR + 1 from a prediction Px (the median corrected by its
    // context's C; at a run's end the run's value or the sample above), or
    // in a run the run's value. The model keeps T.87's state as its decoder
    // does (jls.inc's jl_line(), jl_line_n()): each component's two lines,
    // the contexts' B, C and N (a set for each scan of one component, one
    // for an interleaved scan's components), the runs. A sample in
    // the regular mode or at a run's end is coded as its steps from Px less
    // the blend's (rounded; their fraction, in eighths, the value's), the
    // contexts as a lossless sample's in half the units, the signed ones in
    // the direction of Px's sign; in a run, whether it ends (ls_bit())
    struct LsU {
      int Q, nr, mx, t1, t2, t3, reset, R, run, ra, rl, mask;
      u32 qinv;
      int *L[2];
      i32* c;
    };
    LsU lu[4];
    Buf<i32> lsb, lsx;
    lsb.Init(), lsx.Init();
    const bool il2 = nr && ji.lsilv[cs[0]] == 2;
    int lmode = 0, lqs[4] = {0, 0, 0, 0};
    if (nr) {
      if (M != M0 || ((il2 || pln) && n != ji.nc)) err_raise("corrupt stream: a near-lossless image's %d components", n);
      lsb.resize((sz)n * 2 * (sz)(w + 2));
      lsx.resize((sz)(il2 || pln ? 1 : n) * 365 * 3);
      for (sz k = 0; k < lsx.size(); k += 3) lsx[k + 2] = 1;  // (B, C, N)
      for (int i = 0; i < n; i++) {
        LsU& U = lu[i];
        const int c = cs[i];
        U.nr = ji.llsel[c], U.Q = 2 * U.nr + 1, U.mx = ji.lsp[c][0];
        U.t1 = ji.lsp[c][1], U.t2 = ji.lsp[c][2], U.t3 = ji.lsp[c][3], U.reset = ji.lsp[c][4];
        if (U.mx < 1 || U.mx > 65535 || U.reset < 3 || 2 * U.nr > U.mx) err_raise("corrupt stream: a near-lossless image's parameters");
        // (version 76: RANGE of 2^P - 1 and the clamp a mask, CharLS's way)
        U.R = (ji.lsp[c][5] + 2 * U.nr) / U.Q + 1, U.mask = ji.lsp[c][6];
        U.qinv = 65536u / (u32)U.Q;
        U.run = 0, U.ra = 0, U.rl = 0;
        U.L[0] = lsb.data() + (sz)(2 * i) * (sz)(w + 2) + 1, U.L[1] = U.L[0] + (sz)(w + 2);
        U.c = lsx.data() + (il2 || pln ? 0 : (sz)i * 365 * 3);
      }
    }
    auto ls_q = [](const LsU& U, int d) -> int {
      if (d <= -U.t3) return -4;
      if (d <= -U.t2) return -3;
      if (d <= -U.t1) return -2;
      if (d < -U.nr) return -1;
      if (d <= U.nr) return 0;
      if (d < U.t1) return 1;
      if (d < U.t2) return 2;
      if (d < U.t3) return 3;
      return 4;
    };
    auto ls_corr = [](const LsU& U, int v) -> int {  // (jls.inc's jl_corr())
      if (U.mask) return (v & U.mx) == v ? v : ~(v >> 31) & U.mx;
      return v < 0 ? 0 : v > U.mx ? U.mx : v;
    };
    auto ls_fix = [ls_corr](const LsU& U, int v) -> int {
      if (v < -U.nr)
        v += U.R * U.Q;
      else if (v > U.mx + U.nr)
        v -= U.R * U.Q;
      return ls_corr(U, v);
    };
    auto ls_mod = [](const LsU& U, int e) -> int {  // (any e)
      e %= U.R;
      if (e < 0) e += U.R;
      if (e >= (U.R + 1) / 2) e -= U.R;
      return e;
    };
    auto ls_quant = [](const LsU& U, int e) -> int { return e > 0 ? (e + U.nr) / U.Q : -((U.nr - e) / U.Q); };
    // rows y, y-1, y-2 in turn, a row of mid (above the first), residuals
    // of rows y and y-1; PAD cells each side
    Buf<i32> sb;
    Buf<i16> rsb;
    sb.Init(), rsb.Init();
    sb.resize((sz)6 * RS), rsb.resize((sz)3 * RS);
    i32* srow[3] = {sb.data() + PAD, sb.data() + RS + PAD, sb.data() + 2 * RS + PAD};
    i32* mrow = sb.data() + 3 * RS + PAD;
    for (int X = -PAD; X < M + PAD; X++) mrow[X] = mid;
    // (version 82) the kept part's last row and the one before, above the
    // first: at their ends the samples of the part kept before it (if it
    // continued that one to its left) and of the one after it (if that one
    // continued it), else their own last of each colour
    i32* arow[2] = {sb.data() + 4 * RS + PAD, sb.data() + 5 * RS + PAD};
    const u16* lrc = dl ? le_rec(1).rc : nullptr;
    if (da) {
      const LlEdge& e = le_rec(da);
      const LlEdge* ea = e.lst && da < le_n ? &le_rec(da + 1) : nullptr;
      const LlEdge* eb = da > 1 && le_rec(da - 1).lst ? &le_rec(da - 1) : nullptr;
      for (int r = 0; r < 2; r++) {
        i32* a = arow[r];
        for (int X = 0; X < M; X++) a[X] = st_cl(e.b[(sz)r * M0 + X]);
        for (int k = 1; k <= PAD; k++) {
          a[-k] = ea ? st_cl(ea->b[(sz)r * ea->M0 + ea->M0 - k]) : a[(per - k % per) % per];
          a[M - 1 + k] = eb ? st_cl(eb->b[(sz)r * eb->M0 + k - 1]) : a[M - 1 + k - per * ((k + per - 1) / per)];
        }
      }
    }
    i16* rrow[2] = {rsb.data() + PAD, rsb.data() + RS + PAD};
    // (version 37) each prediction's errors (eighths, to 65535) in rows y
    // and y-1 (version 38: and y-2, ner rows), a row of 0 (above the first),
    // a sample's LL_NE together (0 for those it lacks, to the next multiple
    // of 8); a camera's mosaic's part of them and its rate of the errors'
    // tracking, else the rest's
    enum { LL_NE = (LL_NP + LL_NPT + LL_ND + LL_NPX + 7) & ~7 };
    static_assert(LL_NP + LL_NPT + LL_ND + LL_NPX <= LL_NE && LL_NE % 8 == 0 && (int)LL_NE <= (int)JF_MAX, "a sample's errors");
    const bool mosaic = !nr && (per == 2 || per == 4);
    const int lw = mosaic ? LL_LWM : LL_LW, ltr = mosaic ? LL_LTRM : LL_LTR;
    static_assert(LL_LW >= 0 && LL_LW <= 64 && LL_LWM >= 0 && LL_LWM <= 64 && LL_LCW >= 0 && LL_LCW <= 4, "the neighbours' parts");
    const u32 lka = (u32)(256 - 4 * lw), lkb = (u32)(8 * lw + 1) / 3;  // in 256ths: the error's, the sum's
    // (version 38) the sum's with t components before (LL_LCW samples each)
    u32 lkbn[4];
    for (int t = 0; t < 4; t++) lkbn[t] = (u32)(16 * lw + (6 + LL_LCW * t) / 2) / (u32)(6 + LL_LCW * t);
    Buf<u16> esb;
    esb.Init();
    u16 *erow[3] = {nullptr, nullptr, nullptr}, *ezrow = nullptr;
    const int ner = 3;
    esb.resize((sz)(ner + 1) * LL_NE * RS);
    memset(esb.data(), 0, (sz)(ner + 1) * LL_NE * RS * sizeof(u16));
    for (int q = 0; q < ner; q++) erow[q] = esb.data() + (sz)LL_NE * ((sz)q * RS + PAD);
    ezrow = esb.data() + (sz)LL_NE * ((sz)ner * RS + PAD);
    // (version 82) the kept part's last two rows' errors (of its
    // predictions in this part's order: its kept image as context or not
    // as this one) and its last row's residuals, above the first (0 at
    // their ends); the latest's rows' last samples', left of the rows; this
    // part's, kept as its rows are coded
    static_assert((int)LL_NE == (int)kLlNe, "a sample's errors");
    const bool st_keep = st_on && !ji.cut && h0 >= 2 && M0 >= PAD && le_all_bytes(M0, h0) <= kLeBytes;
    Buf<u16> aeb, kre;
    Buf<i16> arb, krr;
    aeb.Init(), kre.Init(), arb.Init(), krr.Init();
    const u16* aer[2] = {ezrow, ezrow};
    const i16* aru = rsb.data() + 2 * RS + PAD;  // (the row of 0)
    if (da) {
      const LlEdge& e = le_rec(da);
      arb.resize((sz)RS);
      memset(arb.data(), 0, (sz)RS * sizeof(i16));
      memcpy(arb.data() + PAD, e.br, (sz)M * sizeof(i16));
      aru = arb.data() + PAD;
      if (e.kon == (K != nullptr)) {
        aeb.resize((sz)2 * LL_NE * RS);
        memset(aeb.data(), 0, (sz)2 * LL_NE * RS * sizeof(u16));
        for (int r = 0; r < 2; r++) {
          u16* d = aeb.data() + (sz)LL_NE * ((sz)r * RS + PAD);
          memcpy(d, e.be + (sz)r * M0 * LL_NE, (sz)M * LL_NE * sizeof(u16));
          aer[r] = d;
        }
      }
    }
    const bool lerr = dl && le_rec(1).kon == (K != nullptr);
    if (st_keep) kre.resize((sz)h0 * PAD * LL_NE), krr.resize((sz)h0 * PAD);
    // per sample of the row, where it is in its plane (kNone: past a cut
    // image's cut, or past the image's last sample)
    const sz kNone = ~(sz)0;
    Buf<sz> offs;
    offs.Init(), offs.resize((sz)M);
    sz* off = offs.data();
    // (K) the kept image's rows y - 1, y, y + 1, as the samples' (their
    // place in the mosaic's period at the ends)
    Buf<i32> ksb;
    ksb.Init();
    i32* krow[3] = {nullptr, nullptr, nullptr};
    word* KP[4];
    auto krow_fill = [&](int yy) {
      i32* d = krow[yy % 3];
      u64 t = (u64)yy * (u64)M;
      int y0 = (int)(t / (u64)M0), X0 = (int)(t % (u64)M0);
      for (int X = 0; X < M; X++, t++) {
        const int i = LL_IX(X0), x = LL_XX(X0);
        d[X] = t < T ? (i32)(KP[i][(sz)y0 * st[i] + (sz)x] >> tz) : 0;
        if (++X0 == M0) X0 = 0, y0++;
      }
      for (int k = 1; k <= PAD; k++) d[-k] = d[(per - k % per) % per];
      for (int k = 1; k <= PAD; k++) d[M - 1 + k] = d[M - 1 + k - per * ((k + per - 1) / per)];
    };
    Buf<i32> k2b;
    k2b.Init();
    i32* k2row = nullptr;
    word* KP2[4];
    if (K2) {
      for (int i = 0; i < n; i++) KP2[i] = (word*)K2[cs[i]];
      k2b.resize((sz)RS);
      k2row = k2b.data() + PAD;
    }
    if (K) {
      for (int i = 0; i < n; i++) KP[i] = (word*)K[cs[i]];
      ksb.resize((sz)3 * RS);
      for (int r = 0; r < 3; r++) krow[r] = ksb.data() + (sz)r * RS + PAD;
      krow_fill(0);
      if (h > 1) krow_fill(1);
    }
    for (int y = 0; y < h; y++) {
      // (version 76) a cut image's rows past its cut, none of their samples
      // coded: not walked (a JPEG-LS frame's lines past 65535, an LSE's,
      // could be 2^28 of one sample), only counted
      if (ji.cut && y) {
        const int y0 = (int)((u64)y * (u64)M / (u64)M0);
        bool past = true;
        for (int i = 0; i < n && past; i++) past = y0 >= h0 || ji.ll_reach(cs[i], y0) == 0;
        if (past) {
          nsamp += (u64)(h - y) * (u64)M;
          break;
        }
      }
      this->v_ls.boost(nsamp >> 6, false);  // (its rates the same primed: no rise)
      i32* cur = srow[y % 3];
      if (nr)  // (T.87's lines: jl_line())
        for (int i = 0; i < n; i++) {
          // (version 73) a restart: the contexts and the line above as at
          // the scan's start
          const u32 ri = ji.lsri[cs[i]];
          if (ri && y && !((u32)y % ri)) {
            memset(lu[i].L[0] - 1, 0, (sz)2 * (sz)(w + 2) * sizeof(int));
            for (sz k = 0; k < (sz)365 * 3; k += 3) lu[i].c[k] = 0, lu[i].c[k + 1] = 0, lu[i].c[k + 2] = 1;
          }
          int *lc = lu[i].L[y & 1], *lp = lu[i].L[(y & 1) ^ 1];
          lp[w] = lp[w - 1], lc[-1] = lp[0], lu[i].run = 0;
        }
      if (K && y && y + 1 < h) krow_fill(y + 1);
      if (K2) {
        u64 t = (u64)y * (u64)M;
        int y0 = (int)(t / (u64)M0), X0 = (int)(t % (u64)M0);
        for (int X = 0; X < M; X++, t++) {
          const int i = LL_IX(X0), x = LL_XX(X0);
          k2row[X] = t < T ? (i32)(KP2[i][(sz)y0 * st[i] + (sz)x] >> tz) : 0;
          if (++X0 == M0) X0 = 0, y0++;
        }
      }
      const i32* kc = K ? krow[y % 3] : nullptr;
      const i32* ku = K && y ? krow[(y + 2) % 3] : kc;
      const i32* kd = K && y + 1 < h ? krow[(y + 1) % 3] : kc;
      const i32* u1 = y ? srow[(y + 2) % 3] : da ? arow[0] : mrow;
      const i32* u2 = y > 1 ? srow[(y + 1) % 3] : da ? arow[y ^ 1] : u1;
      i16* rc = rrow[y & 1];
      const i16* ru = y ? rrow[(y & 1) ^ 1] : aru;
      u16* ec = erow[y % ner];
      const u16* eu = y ? erow[(y + ner - 1) % ner] : aer[0];
      // (version 38) a mosaic's samples above of its colour: row y-2's
      const u16* ea = mosaic ? (y > 1 ? erow[(y + ner - 2) % ner] : aer[y ^ 1]) : eu;
      memset(rc - PAD, 0, (sz)RS * sizeof(i16));
      if (lrc) {
        const LlEdge& e = le_rec(1);
        for (int k = 1; k <= PAD; k++) rc[-k] = e.rr[(sz)y * PAD + PAD - k];
        if (lerr) memcpy(ec - (sz)PAD * LL_NE, e.re + (sz)y * PAD * LL_NE, (sz)PAD * LL_NE * sizeof(u16));
      }
      // left of the row: the row above's first samples of each colour
      // (version 82: or the latest part's row's last samples)
      if (lrc)
        for (int k = 1; k <= PAD; k++) cur[-k] = st_cl(lrc[(sz)y * PAD + PAD - k]);
      else
        for (int k = 1; k <= PAD; k++) cur[-k] = u1[(per - k % per) % per];
      {
        // (a cut image's samples past the cut are not coded: zero, as the
        // compressor checked, cut_dead_zero())
        u64 t = (u64)y * (u64)M;
        int y0 = (int)(t / (u64)M0), X0 = (int)(t % (u64)M0);
        int reach[4];
        for (int i = 0; i < n; i++) reach[i] = ji.ll_reach(cs[i], y0);
        for (int X = 0; X < M; X++, t++) {
          const int i = LL_IX(X0), x = LL_XX(X0);  // (M a multiple of n: i is LL_IX(X))
          off[X] = t < T && x < reach[i] ? (sz)y0 * st[i] + (sz)x : kNone;
          if (++X0 == M0) {
            X0 = 0, y0++;
            for (int c = 0; c < n; c++) reach[c] = y0 < h0 ? ji.ll_reach(cs[c], y0) : 0;
          }
        }
        if (ENC)
          for (int X = 0; X < M; X++) cur[X] = off[X] != kNone ? P[LL_IX(X)][off[X]] >> tz : 0;
      }
      {
        for (int X = 0; X < M; X++) {
          const int i = LL_IX(X), par = pln ? (y & 1) | (X % w >= (w + 1) / 2) << 1 : LL_PAR;
          const int col = (cs[0] + (pln ? i : X % per)) & 3, k = col << LL_KB | par;
          // the other components' samples: in a mosaic L the one to the left
          // (the colour coded before), RN the one to the right above (co, ro
          // 1); in pln's rows the previous component's in the same column
          // (co), RN the next one's above (the first's to the right for the
          // last: ro), none for the first (cr false: as with period 1)
          const bool cr = per > 1 || (pln && i);
          const int co = pln && i ? w : 1, ro = pln && i ? (i + 1 < n ? w : 1 - (n - 1) * w) : 1;
          if (off[X] == kNone) {
            cur[X] = 0;
            continue;
          }
          const i32 W = cur[X - per], WW = cur[X - 2 * per], N = u1[X], NW = u1[X - per], NE = u1[X + per];
          const i32 NN = u2[X], NNW = u2[X - per], NNE = u2[X + per];
          // (version 106) the match model's entry, fetched ahead of the
          // predictions
          u32* me = nullptr;
          u32 mch = 0;
          if (mm_on) {
            const u64 ha = (u64)(u16)W | (u64)(u16)N << 16 | (u64)(u16)NW << 32 | (u64)(u16)NE << 48;
            const u64 hb = (u64)(u16)WW | (u64)(u16)NN << 16 | (u64)col << 32;
            u64 hh = ha * 0x9E3779B97F4A7C15ull ^ hb * 0xC2B2AE3D27D4EB4Full;
            hh ^= hh >> 29, hh *= 0xBF58476D1CE4E5B9ull;
            me = mmt.data() + (sz)(hh >> (64 - mmk)), mch = (u32)(hh >> 8 & 0xFF) | 1;
            __builtin_prefetch(me, 1);
          }
          const i32 L = cur[X - co], LW = cur[X - co - per], LN = u1[X - co], RN = u1[X + ro];
          const i32 LNN = u2[X - co], RNN = u2[X + ro];
          jols2& FF = K ? tlfit[k] : lfit[k];
          jols& F = FF.f[0];
          jols& F2 = FF.f[1];
          i32* errs = K ? tll_err[k] : ll_err[k];
          int np = LL_NP;
          i32 dp[LL_NP + LL_NPT + LL_ND + LL_NPX];
          dp[0] = 8 * W, dp[1] = 8 * N, dp[2] = 8 * q_clamp<i32>(W + N - NW, 0, maxv);
          {
            i32 mx = W > N ? W : N, mn = W < N ? W : N;
            dp[3] = 8 * (NW >= mx ? mn : NW <= mn ? mx : W + N - NW);
          }
          dp[4] = 4 * (W + NE);
          dp[5] = 8 * NN, dp[6] = 8 * q_clamp<i32>(W + NN - NNW, 0, maxv);
          dp[7] = 8 * q_clamp<i32>(W + L - LW, 0, maxv), dp[8] = 8 * q_clamp<i32>(N + L - LN, 0, maxv);
          dp[9] = 4 * (LN + RN);
          i32 fx[LL_NF + LL_NFT + LL_NX + 1] = {j_sat16(N - W), j_sat16(NW - W), j_sat16(NE - W), j_sat16(WW - W), j_sat16(NN - W),
                               j_sat16(NNW - W), j_sat16(NNE - W)};
          if (cr)
            fx[7] = j_sat16(L - W), fx[8] = j_sat16(LW - W), fx[9] = j_sat16(LN - W), fx[10] = j_sat16(RN - W),
            fx[11] = j_sat16(LNN - W), fx[12] = j_sat16(RNN - W);
          if (LL_RIN) fx[13] = rc[X - per], fx[14] = ru[X], fx[15] = cr ? rc[X - co] : 0;
          if (LL_RIN > 3) fx[16] = ru[X - per], fx[17] = ru[X + per];
          if (LL_RIN > 5) fx[18] = cr ? ru[X - co] : 0, fx[19] = cr ? ru[X + ro] : 0;
          i32 Tk = 0, eT = 0;
          if (K) {
            eT = q_abs(W - kc[X - per]) + q_abs(N - ku[X]) + q_abs(NW - ku[X - per]) + q_abs(NE - ku[X + per]);
            const i32 TW = kc[X - per], TN = ku[X], TNW = ku[X - per];
            Tk = kc[X];
            fx[LL_NF] = j_sat16(Tk - W), fx[LL_NF + 1] = j_sat16(TW - W), fx[LL_NF + 2] = j_sat16(kc[X + per] - W);
            fx[LL_NF + 3] = j_sat16(TN - W), fx[LL_NF + 4] = j_sat16(kd[X] - W), fx[LL_NF + 5] = j_sat16(TNW - W);
            dp[12] = 8 * Tk, dp[13] = 8 * q_clamp<i32>(Tk + W - TW, 0, maxv), dp[14] = 8 * q_clamp<i32>(Tk + N - TN, 0, maxv);
            i32 mx = TW > TN ? TW : TN, mn = TW < TN ? TW : TN;
            const i32 mt = TNW >= mx ? mn : TNW <= mn ? mx : TW + TN - TNW;
            dp[15] = 8 * q_clamp<i32>(dp[3] / 8 + Tk - mt, 0, maxv);
            np = LL_NP + 4;
            if (cr) fx[LL_NF + 6] = j_sat16(kc[X - co] - W), dp[np++] = 8 * q_clamp<i32>(Tk + L - kc[X - co], 0, maxv);
            if (K2) fx[LL_NF + 7] = j_sat16(k2row[X] - W), dp[np++] = 4 * (Tk + k2row[X]);
          }
          // (version 35) with the component before: predictions on the
          // difference from it, its samples around as inputs (after the
          // kept frame's)
          const bool df = cr;
          const int b = K ? LL_NF + LL_NFT : LL_NF;
          const i32 LNW = u1[X - co - per], LNE = u1[X - co + per], LWW = cur[X - co - 2 * per];
          const i32 nx[3] = {cr ? j_sat16(LNW - W) : 0, cr ? j_sat16(LNE - W) : 0, cr ? j_sat16(LWW - W) : 0};
          for (int j = 0; j < LL_NX; j++) fx[b + j] = nx[j];
          if (df) {
            auto med = [](i32 a, i32 c, i32 d) -> i32 {
              const i32 mx = a > c ? a : c, mn = a < c ? a : c;
              return d >= mx ? mn : d <= mn ? mx : a + c - d;
            };
            const i32 a = W - LW, c = N - LN, d = NW - LNW;
            dp[np++] = 8 * q_clamp<i32>(L + med(a, c, d), 0, maxv);
            dp[np++] = 8 * q_clamp<i32>(L + a + c - d, 0, maxv);
            if (LL_ND > 2 && per == 3) {
              const i32 L2 = cur[X - 2];
              dp[np++] = 8 * q_clamp<i32>(L2 + med(W - cur[X - 2 - per], N - u1[X - 2], NW - u1[X - 2 - per]), 0, maxv);
            }
          }
          i64 fs = F.predict(fx);
          dp[10] = 8 * W + (i32)q_clamp<i64>(fs >> 13, -((i64)1 << 22), (i64)1 << 22);
          if (LL_TWO) {
            i64 fs2 = F2.predict(fx);
            dp[11] = 8 * W + (i32)q_clamp<i64>(fs2 >> 13, -((i64)1 << 22), (i64)1 << 22);
          } else
            dp[11] = dp[10];
          // (version 39) two more from the fits of those before them, fast and
          // slow: their differences from W (but W's own, 0) the inputs
          jols2* SF = nullptr;
          SF = &lsfit[K ? 1 : 0][k];
          const int ns = np - 1;
          if (SF->f[0].n != ns) {
            // (a class's predictions change only with the image's kind:
            // the fits start again)
            SF->Quit(), SF->Init(ns, LL_SFD, LL_SFD2, LL_SFS);
            memset(SF->f[0].w, 0, sizeof SF->f[0].w), memset(SF->f[1].w, 0, sizeof SF->f[1].w);
          }
          alignas(16) i32 sx[LL_NE];
          for (int j = 0; j < ns; j++) sx[j] = j_sat16(dp[j + 1] - 8 * W);
          for (int j = ns; j < ((ns + 3) & ~3); j++) sx[j] = 0;
          const i64 s0 = SF->f[0].predict(sx), s1 = SF->f[1].predict(sx);
          dp[np++] = 8 * W + (i32)q_clamp<i64>(s0 >> 16, -((i64)1 << 22), (i64)1 << 22);
          dp[np++] = 8 * W + (i32)q_clamp<i64>(s1 >> 16, -((i64)1 << 22), (i64)1 << 22);
          // the blend, of the predictions' differences from W (weights 1/err^LL_WP)
          i64 ws = 0, wp = 0, we = 0;
          i64 ws2, wp2, we2;  // (version 39) without the fits' two
          const int nb2 = SF ? np - LL_NPX : np;
          i32 pmx = INT32_MIN, pmn = INT32_MAX;
          i32 ee[LL_NE];
          const u16 *a1 = ec + (X - per) * LL_NE, *a2 = ec + (X - 2 * per) * LL_NE, *b0 = ea + X * LL_NE,
                    *b1 = ea + (X - per) * LL_NE, *b2 = ea + (X + per) * LL_NE, *b3 = ea + (X + 2 * per) * LL_NE;
          // (version 38) the components before at the pixel: nb of them
          // (X - co, X - 2 co, ...), for the first LL_NP predictions
          // (formed for those nb alone: the others would be before the
          // rows' start)
          const int nb = cr && !mosaic ? i : 0;
          const u16* lb[3] = {ec, ec, ec};
          for (int c = 0; c < nb; c++) lb[c] = ec + (X - (c + 1) * co) * LL_NE;
#ifdef PJPG_AVX2
          // (eight at once; errs[] read to np only)
          const __m256i ka = _mm256_set1_epi32((i32)lka), kb = _mm256_set1_epi32((i32)lkb), kn = _mm256_set1_epi32((i32)lkbn[nb]);
          const __m256i io = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
          auto ld = [](const u16* q) { return _mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)q)); };
          for (int g = 0; g < np; g += 8) {
            const __m256i m = _mm256_cmpgt_epi32(_mm256_set1_epi32(np - g), io);
            const __m256i t = _mm256_add_epi32(_mm256_add_epi32(ld(a1 + g), ld(a2 + g)), _mm256_add_epi32(ld(b0 + g), ld(b1 + g)));
            __m256i sm = _mm256_add_epi32(t, _mm256_add_epi32(ld(b2 + g), ld(b3 + g))), k = kb;
            if (nb && g < LL_NP) {
              const __m256i mb = _mm256_cmpgt_epi32(_mm256_set1_epi32(LL_NP - g), io);
              __m256i l = ld(lb[0] + g);
              for (int c = 1; c < nb; c++) l = _mm256_add_epi32(l, ld(lb[c] + g));
              sm = _mm256_add_epi32(sm, _mm256_and_si256(_mm256_mullo_epi32(l, _mm256_set1_epi32(LL_LCW)), mb));
              k = _mm256_blendv_epi8(kb, kn, mb);
            }
            const __m256i e = _mm256_mullo_epi32(_mm256_maskload_epi32(errs + g, m), ka);
            _mm256_storeu_si256((__m256i*)(ee + g), _mm256_srli_epi32(_mm256_add_epi32(e, _mm256_mullo_epi32(sm, k)), 8));
          }
#else
          for (int j = 0; j < np; j++) {
            u32 sm = (u32)a1[j] + a2[j] + b0[j] + b1[j] + b2[j] + b3[j], k = lkb;
            if (nb && j < LL_NP) {
              for (int c = 0; c < nb; c++) sm += (u32)LL_LCW * lb[c][j];
              k = lkbn[nb];
            }
            ee[j] = (i32)(((u32)errs[j] * lka + sm * k) >> 8);
          }
#endif
#if LL_TLOC
          if (K) {
            const i64 eS = q_abs((i32)rc[X - per]) + q_abs((i32)ru[X]) + q_abs((i32)ru[X - per]) + q_abs((i32)ru[X + per]);
            const i64 cc = (i64)LL_TLOC << lsh;
            for (int j = LL_NP; j < np; j++) {
              // (version 38) from the blend's error, the samples around's part in it
              const i64 eb = ee[j];
              i64 e = eb * ((i64)eT + cc) / (eS + cc);
              e = q_clamp<i64>(e, eb / 16, eb * 16);
              ee[j] = (i32)q_clamp<i64>(e, 1, 1 << 19);
            }
          }
#endif
          i32 emin = ee[0];
          for (int j = 1; j < np; j++) emin = ee[j] < emin ? ee[j] : emin;
          emin = emin > 1 ? emin : 1;
          const u64 einv = ((u64)1 << 40) / (u64)emin;
          auto blend = [&](int j) {
            i64 e = q_clamp<i32>(ee[j], 1, 1 << 19);
            const u64 rr = ((u64)e * einv) >> 32;
            i64 wt = ll_weight((u32)(rr < ((u64)1 << 30) ? rr : (u64)1 << 30));
            i64 d = q_clamp<i64>((i64)dp[j] - 8 * W, -((i64)1 << 19), (i64)1 << 19);
            ws += wt, wp += wt * d, we += wt * e;
          };
          for (int j = 0; j < nb2; j++) blend(j);
          ws2 = ws, wp2 = wp, we2 = we;
          for (int j = nb2; j < np; j++) blend(j);
          for (int j = 0; j < np; j++)
            if (j != LL_NP - 1) pmx = dp[j] > pmx ? dp[j] : pmx, pmn = dp[j] < pmn ? dp[j] : pmn;
          i32 p = 8 * W + (i32)(wp / ws);
          i32 econf = (i32)(we / ws);
          const u32 dh = q_abs(W - WW) + q_abs(N - NW) + q_abs(NE - N), dv = q_abs(W - NW) + q_abs(N - NN) + q_abs(NE - NNE);
          // (version 39) the blend without the fits' two where that has
          // erred less, by class and activity (the weights 1 at least: ws2
          // is not 0)
          const i32 pf = p, pn = SF ? 8 * W + (i32)(wp2 / ws2) : p;
          u32* sg = nullptr;
          if (SF) {
            const u32 ga = q_mb((dh + dv) >> lsh);
            sg = ll_sg[K ? 1 : 0][k][ga < 15 ? ga : 15];
            if (sg[1] < sg[0]) p = pn, econf = (i32)(we2 / ws2);
          }
          // (version 36) plus the mean of its errors (before this) in its
          // context, where that has erred less there: which side of it the
          // samples around and two extrapolations are on, and the
          // activity's class
          const i32 pb = p;
          i32 pc = p;
          LlBc* bc = nullptr;
          const i32 pu = (p + 7) >> 3;  // 8 x < p: x < pu (p/8 rounded up)
          const u32 t = (u32)(W < pu) | (u32)(N < pu) << 1 | (u32)(NW < pu) << 2 | (u32)(NE < pu) << 3 | (u32)(WW < pu) << 4 |
                        (u32)(NN < pu) << 5 | (u32)(2 * N - NN < pu) << 6 | (u32)(2 * W - WW < pu) << 7;
          const u32 c = t << 3 | q_mb((dh + dv) >> lsh) >> 1;
          bc = &ll_bc[K ? 1 : 0][k][c];
          const u32 sa = q_abs(bc->s), qa = (sa * ll_bc_rcp.t[bc->n]) >> 22;
          pc = q_clamp<i32>(p + (bc->s < 0 ? -(i32)qa : (i32)qa), 0, 8 * maxv);
          p = bc->eb <= bc->ea ? pc : q_clamp<i32>(p, 0, 8 * maxv);
          const i32 pi = q_clamp<i32>((p + 4) >> 3, 0, maxv);
          const i32 p8 = p - 8 * pi;
          const i32 rW = rc[X - per], rN = ru[X], rNW = ru[X - per], rNE = ru[X + per];
          H_ls_v D;
          D.cls = col, D.par = par;
          D.conf = (int)q_mb((u32)econf >> (5 + lsh));
          D.spread = (int)q_mb((u32)(pmx - pmn) >> (3 + lsh));
          D.ctxr = (int)q_mb((q_abs(rW) + q_abs(rN)) >> lsh);
          D.sra = q_clip(rN >> lsh, 8) + 8, D.srl = q_clip(rW >> lsh, 8) + 8;
          D.aal = (int)q_mb((q_abs(rNW) + q_abs(rNE)) >> lsh);
          // (version 35) with the component before: the activity the
          // lesser of its and that of the differences from it
          u32 act = dh + dv;
          if (df) {
            const i32 aW = W - LW, aWW = WW - cur[X - co - 2 * per], aN = N - LN, aNW = NW - u1[X - co - per];
            const i32 aNE = NE - u1[X - co + per], aNN = NN - u2[X - co];
            const u32 xh = q_abs(aW - aWW) + q_abs(aN - aNW) + q_abs(aNE - aN), xv = q_abs(aW - aNW) + q_abs(aN - aNN);
            const u32 xa = xh + xv + xv / 2;
            act = xa < act ? xa : act;
          }
          D.act = (int)q_mb(act >> lsh);
          D.lvl = (int)(((u32)pi << 4) >> bits);
          D.frac = p8 + 4;
          D.d0 = (int)q_pb((dp[0] - p) >> lsh), D.d1 = (int)q_pb((dp[1] - p) >> lsh);
          D.d2 = (int)q_pb((dp[LL_TD2 && K ? 13 : 2] - p) >> lsh), D.d3 = (int)q_pb((dp[LL_TD3 && K ? 12 : 3] - p) >> lsh);
          D.d4 = (int)q_pb((dp[LL_NP - 1] - p) >> lsh);
          D.xr = cr ? (int)q_pb((8 * (i32)rc[X - co]) >> lsh) : 15;
          D.gdir = 2 * dh < dv ? 0 : 2 * dv < dh ? 2 : 1;
          {  // (version 72) JPEG-LS's gradients' classes, by its default thresholds, the sign kept
            const i32 f = (q_min<i32>(maxv, 4095) + 128) >> 8, T1 = f + 2, T2 = 4 * f + 3, T3 = 17 * f + 4;
            auto gq = [T1, T2, T3](i32 d) -> int {
              const i32 a = d < 0 ? -d : d;
              const int q = a == 0 ? 0 : a < T1 ? 1 : a < T2 ? 2 : a < T3 ? 3 : 4;
              return d < 0 ? 4 - q : 4 + q;
            };
            D.qa = gq(NE - N), D.qb = gq(N - NW), D.qc = gq(NW - W);
            // (version 74) a colour component's on the differences from the
            // one before at the pixel
            D.xa = D.qa, D.xb = D.qb, D.xc = D.qc;
            if (df && !mosaic && !nr) {
              const i32 bN = N - LN, bW = W - LW, bNW = NW - LNW, bNE = NE - LNE;
              D.xa = gq(bNE - bN), D.xb = gq(bN - bNW), D.xc = gq(bNW - bW);
            }
          }
          this->stage(STG_LS);
          i32& nl = K ? tll_nl[k][D.lvl] : ll_nl[k][D.lvl];
          const i32 la = 8 * (q_abs(rW) + q_abs(rN) + q_abs(rNW) + q_abs(rNE));
          const i32 es = LL_ES;
          i32 r, v;
          if (!nr) {
            this->v_ls.make_select(D);
            if (me) {
              const u32 e = *me;
              if ((e >> 16 & 0xFF) == mch) {
                const u32 cnt = e >> 24;
                this->v_ls.mon = true, this->v_ls.mcv = (i32)(e & 0xFFFF) - pi;
                this->v_ls.mb = (int)((cnt < 15 ? cnt : 15) * 5 + (mmr < 4 ? mmr : 4));
              }
            }
            // (version 44: the centre the fast fit's prediction, the scale
            // widened by its distance from the blend)
            i32 mu8 = p8, es1 = es;
            i64* cw = nullptr;
            i64 dfc = 0;
            if (SF) {
              const i64 dfa = (i64)dp[np - 2] - p;
              dfc = q_clamp<i64>(dfa, -((i64)1 << 20), (i64)1 << 20);
              mu8 = p8 + (i32)dfc;
              es1 = es + (i32)q_clamp<i64>(dfa < 0 ? -dfa : dfa, 0, (i64)1 << 22);
              // (version 46) in a camera's mosaic, a fraction w of the way
              // (1/4096s, 0 to 1.5): the slope of the blend's error on the
              // distance, least squares by kept frame and class; the scale
              // widened by w times the distance (the cameras' raw images
              // 0.03 to 0.05 % smaller, but the 350D's 0.02 % larger)
              if (mosaic) {
                cw = ll_cw[K ? 1 : 0][k];
                const i64 w12 = q_clamp<i64>(cw[0] * 4096 / cw[1], 0, 6144);
                mu8 = p8 + (i32)((dfc * w12) >> 12);
                es1 = es + (i32)(((dfc < 0 ? -dfc : dfc) * w12) >> 12);
              }
            }
            r = this->v_ls.value(ENC ? cur[X] - pi : 0, true, p8, p8, mu8, es1);
            v = (pi + r) & 0xFFFF;
            if (me) {
              const u32 e = *me;
              u32 cnt = 0;
              if (this->v_ls.mon) {
                const bool hit = (i32)(e & 0xFFFF) == v;
                mmr = hit ? mmr + 1 : 0, cnt = hit ? (e >> 24) + ((e >> 24) < 255) : 0;
              }
              *me = cnt << 24 | mch << 16 | (u32)v;
              this->v_ls.mon = false;
            }
            if (cw) {
              const i64 t = 8 * (i64)r - p8;
              cw[0] += t * dfc - (cw[0] >> 9);
              cw[1] += dfc * dfc - (cw[1] >> 9);  // (at least 1)
            }
          } else {
            // (version 18) T.87's lattice at the sample: in a run, whether
            // it goes on (mode 1, the run's value) or ends here (mode 2:
            // Px and its direction s from the run's value and the sample
            // above, jls.inc's jl_ri_pix(); a sample interleaved scan's
            // run, of all components at once, jl_line_n()), else the
            // regular mode's (0: jl_reg())
            LsU& U = lu[i];
            const int x = LL_XX(X);
            int* lc = U.L[y & 1];
            const int* lp = U.L[(y & 1) ^ 1];
            const i32 pin = pi < U.mx ? pi : U.mx, pf8 = q_clamp<i32>(p8, -4, 3);
            const i32 es2 = (i32)(((u64)(u32)es * U.qinv) >> 16);
            int mode = 0, Px = 0, s = 1, nz = 0;
            // a run's contexts: its length so far, whether the samples above
            // (its ends') are close to its value (nb, nd) or are it (eq),
            // how far the blend's prediction is from it, the blend's error
            int rk[kLsT];
            auto run_ctx = [&](const LsU& R, int nb, int nd, int eq) -> int {
              const int rl = R.rl;
              const int rlb = rl < 3 ? rl : q_min(7, 33 - __builtin_clz((u32)(rl - 1)));
              const i32 d = q_abs(8 * (pin - R.ra) + pf8);
              const int pd = d < 2 * R.Q ? 0 : d < 6 * R.Q ? 1 : 2, eb = es2 < 16 ? 0 : es2 < 64 ? 1 : 2;
              const int pd5 = d < R.Q ? 0 : d < 2 * R.Q ? 1 : d < 4 * R.Q ? 2 : d < 8 * R.Q ? 3 : 4;
              const int eb4 = es2 < 12 ? 0 : es2 < 24 ? 1 : es2 < 48 ? 2 : 3;
              const int nbd = nb + 2 * nd;
              rk[0] = rlb * 4 + nbd;
              rk[1] = (pd5 * 4 + eb4) * 2 + nb;
              rk[2] = eq * 2 + (rl > 0);
              rk[3] = ((rlb * 4 + nbd) * 3 + pd) * 3 + eb;
              return rlb;
            };
            if (il2) {
              LsU& J = lu[0];
              if (i == 0) {
                if (!J.run) {
                  bool all = true;
                  for (int j = 0; j < n; j++) {
                    const LsU& V = lu[j];
                    const int *a = V.L[y & 1], *b = V.L[(y & 1) ^ 1];
                    lqs[j] = (ls_q(V, b[x + 1] - b[x]) * 9 + ls_q(V, b[x] - b[x - 1])) * 9 + ls_q(V, b[x - 1] - a[x - 1]);
                    all = all && !lqs[j];
                  }
                  if (all) {
                    J.run = 1, J.rl = 0;
                    for (int j = 0; j < n; j++) lu[j].ra = lu[j].L[y & 1][x - 1];
                  }
                }
                lmode = 0;
                if (J.run) {
                  bool go = true, nb = true, nd = true;
                  int eq = 15;
                  for (int j = 0; j < n; j++) {
                    const LsU& V = lu[j];
                    const int* b = V.L[(y & 1) ^ 1];
                    if (ENC) go = go && cur[X + j] == V.ra;
                    nb = nb && q_abs(V.ra - b[x]) <= V.nr;
                    nd = nd && q_abs(V.ra - b[x + 1]) <= V.nr;
                    eq &= (b[x - 1] == V.ra) | (b[x] == V.ra) << 1 | (b[x + 1] == V.ra) << 2 | (b[q_min(x + 2, w)] == V.ra) << 3;
                  }
                  const int ws = run_ctx(J, nb, nd, eq);
                  go = !ls_bit(rk, ws, !go);
                  lmode = go ? 1 : 2;
                  if (!go || x == w - 1)
                    J.run = 0;
                  else
                    J.rl++;
                }
              }
              mode = lmode;
              if (mode == 2) Px = lp[x], s = Px < U.ra ? -1 : 1;
            } else {
              if (!U.run) {
                lqs[i] = (ls_q(U, lp[x + 1] - lp[x]) * 9 + ls_q(U, lp[x] - lp[x - 1])) * 9 + ls_q(U, lp[x - 1] - lc[x - 1]);
                if (!lqs[i]) U.run = 1, U.rl = 0, U.ra = lc[x - 1];
              }
              if (U.run) {
                const int Rb = lp[x];
                const bool nb = q_abs(U.ra - Rb) <= U.nr, nd = q_abs(U.ra - lp[x + 1]) <= U.nr;
                const int eq = (lp[x - 1] == U.ra) | (Rb == U.ra) << 1 | (lp[x + 1] == U.ra) << 2 | (lp[q_min(x + 2, w)] == U.ra) << 3;
                const int ws = run_ctx(U, nb, nd, eq);
                const int go = !ls_bit(rk, ws, ENC ? cur[X] != U.ra : 0);
                mode = go ? 1 : 2;
                if (!go || x == w - 1)
                  U.run = 0;
                else
                  U.rl++;
                if (!go) Px = nb ? U.ra : Rb, s = nb || Rb > U.ra ? 1 : -1, nz = nb;
              }
            }
            if (mode == 1)
              v = U.ra;
            else {
              i32* cx = nullptr;
              if (mode == 0) {
                const int qs = lqs[i], sg = qs >> 31;
                cx = U.c + (sz)((qs ^ sg) - sg) * 3;
                s = sg ? -1 : 1;
                const int a = lc[x - 1], b = lp[x], c = lp[x - 1];
                const int mx = a > b ? a : b, mn = a > b ? b : a;
                Px = (c >= mx ? mn : c <= mn ? mx : a + b - c) + s * cx[1];
                Px = ls_corr(U, Px);
              }
              // the steps e from Px: coded as their difference from the
              // blend's (its fraction of a step f8, in eighths)
              const i32 d8 = s * (8 * (pin - Px) + pf8), hq = U.Q >> 1;
              i32 kq8 = d8 >= 0 ? (d8 + hq) / U.Q : -((hq - d8) / U.Q);
              // (a run's end of the type with Px its value: not 0 steps,
              // coded as e - 1 above 0, the prediction folded to match)
              if (nz) kq8 = kq8 >= 8 ? kq8 - 8 : kq8 <= -8 ? kq8 : (kq8 - 8) >> 1;
              const i32 kh = (kq8 + 4) >> 3, f8 = kq8 - 8 * kh;
              const int Rm = U.R - nz, lo = (U.R + 1) / 2 - U.R;
              auto mod2 = [Rm, lo](int t) -> int {  // (to lo .. lo + Rm - 1)
                t = (t - lo) % Rm;
                return (t < 0 ? t + Rm : t) + lo;
              };
              const int khm = mod2(kh);
              int e = ENC ? ls_mod(U, ls_quant(U, s * (cur[X] - Px))) : 0;
              if (ENC && nz && e > 0) e--;
              const int L2 = lsh - 1;  // (in half samples, at most 10 bits)
              auto sc = [L2](i32 a) -> i32 { return L2 >= 0 ? a >> L2 : (i32)((u32)a << -L2); };
              auto scu = [L2](u32 a) -> u32 { return L2 >= 0 ? a >> L2 : q_min<u32>(a, 1u << 24) << -L2; };
              D.conf = (int)q_mb(scu((u32)econf >> 5));
              D.spread = (int)q_mb(scu((u32)(pmx - pmn) >> 3));
              D.ctxr = (int)q_mb(scu(q_abs(rW) + q_abs(rN)));
              D.sra = q_clip(sc(s * rN), 8) + 8, D.srl = q_clip(sc(s * rW), 8) + 8;
              D.aal = (int)q_mb(scu(q_abs(rNW) + q_abs(rNE)));
              D.act = (int)q_mb(scu(act));
              D.frac = f8 + 4;
              D.d0 = (int)q_pb(sc(s * (dp[0] - p))), D.d1 = (int)q_pb(sc(s * (dp[1] - p)));
              D.d2 = (int)q_pb(sc(s * (dp[LL_TD2 && K ? 13 : 2] - p)));
              D.d3 = (int)q_pb(sc(s * (dp[LL_TD3 && K ? 12 : 3] - p)));
              D.d4 = (int)q_pb(sc(s * (dp[LL_NP - 1] - p)));
              D.xr = cr ? (int)q_pb(sc(8 * s * (i32)rc[X - co])) : 15;
              if (cx) {  // (version 72) the image's own context's classes, the sign folded as the residual is
                const int A = (int)((cx - U.c) / 3), c3 = (A + 4) % 9 - 4, A2 = (A - c3) / 9, c2 = (A2 + 4) % 9 - 4;
                D.qa = (A2 - c2) / 9, D.qb = c2 + 4, D.qc = c3 + 4;
                D.xa = D.qa, D.xb = D.qb, D.xc = D.qc;
              }
              this->v_ls.make_select(D);
              const i32 rr = this->v_ls.value(ENC ? mod2(e - khm) : 0, true, f8, f8, f8, es2);
              if (!ENC) e = mod2(khm + rr);
              if (nz && e >= 0) e++;
              if (cx) {  // (jls.inc's jl_upd(), but for A)
                i32 &B = cx[0], &C = cx[1], &N = cx[2];
                B += e * U.Q;
                if (N == U.reset) B >>= 1, N >>= 1;
                N++;
                if (B + N <= 0) {
                  B += N;
                  if (B <= -N) B = -N + 1;
                  if (C > -128) C--;
                } else if (B > 0) {
                  B -= N;
                  if (B > 0) B = 0;
                  if (C < 127) C++;
                }
              }
              v = ls_fix(U, Px + s * e * U.Q);
            }
            // (the compressor: the sample T.87's decoder gave, else the
            // model's state is not the decoder's)
            if (ENC && v != cur[X]) err_raise("internal: a near-lossless sample off its lattice");
            lc[x] = v;
            r = v - pi;
          }
          this->rco_->tc_syms[STG_LS]++;
          cur[X] = v;
          if (!ENC) P[i][off[X]] = (word)(v << tz);
          rc[X] = (i16)q_clamp<i32>(r, -32767, 32767);
          const i32 v8 = 8 * v;
          {
            u32 ae = q_abs(v8 - p);
            nl += (4 * (i32)(ae < (1u << 20) ? ae : (1u << 20)) - nl) >> 5;
          }
          if (bc) {
            bc->s += q_clamp<i32>(v8 - pb, -LL_BCC, LL_BCC);
            if (++bc->n >= LL_BCL) bc->s /= 2, bc->n /= 2;
            bc->ea += (i32)q_abs(v8 - pb) - (bc->ea >> LL_BCG);
            bc->eb += (i32)q_abs(v8 - pc) - (bc->eb >> LL_BCG);
          }
#ifdef PJPG_AVX2
          {
            // (eight at once; dp[] and errs[] to np only)
            const __m256i vv = _mm256_set1_epi32(v8), cap = _mm256_set1_epi32(1 << 20);
            const __m128i sh = _mm_cvtsi32_si128(ltr);
            for (int g = 0; g < np; g += 8) {
              const __m256i m = _mm256_cmpgt_epi32(_mm256_set1_epi32(np - g), _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7));
              const __m256i ae = _mm256_and_si256(_mm256_abs_epi32(_mm256_sub_epi32(vv, _mm256_maskload_epi32(dp + g, m))), m);
              const __m256i tg = _mm256_slli_epi32(_mm256_min_epi32(ae, cap), 2), e = _mm256_maskload_epi32(errs + g, m);
              _mm256_maskstore_epi32(errs + g, m, _mm256_add_epi32(e, _mm256_sra_epi32(_mm256_sub_epi32(tg, e), sh)));
              if (ec)
                _mm_storeu_si128((__m128i*)(ec + X * LL_NE + g), _mm_packus_epi32(_mm256_castsi256_si128(ae), _mm256_extracti128_si256(ae, 1)));
            }
          }
#else
          for (int j = 0; j < np; j++) {
            u32 ae = q_abs(v8 - dp[j]);
            i32 target = 4 * (i32)(ae < (1u << 20) ? ae : (1u << 20));
            errs[j] += (target - errs[j]) >> ltr;
            if (ec) ec[X * LL_NE + j] = (u16)(ae < 65535 ? ae : 65535);
          }
          if (ec)
            for (int j = np; j < ((np + 7) & ~7); j++) ec[X * LL_NE + j] = 0;
#endif
          if (LL_TWO)
            FF.update(v - W);
          else
            F.update(v - W);
          if (SF) {
            SF->update(v8 - 8 * W);
            const u32 ef = q_abs(v8 - pf), en = q_abs(v8 - pn), cap = 1u << 19;
            sg[0] += (ef < cap ? ef : cap) - (sg[0] >> LL_SGS), sg[1] += (en < cap ? en : cap) - (sg[1] >> LL_SGS);
          }
        }
      }
      // right of the row: its last samples of each colour
      for (int k = 1; k <= PAD; k++) cur[M - 1 + k] = cur[M - 1 + k - per * ((k + per - 1) / per)];
      nsamp += (u64)M;
      if (pg_) pg_row((u64)M, (u64)M);
      if (st_keep) {
        memcpy(kre.data() + (sz)y * PAD * LL_NE, ec + (sz)(M - PAD) * LL_NE, (sz)PAD * LL_NE * sizeof(u16));
        memcpy(krr.data() + (sz)y * PAD, rc + M - PAD, (sz)PAD * sizeof(i16));
      }
    }
    // (version 82) kept for a later part to continue (else the latest's
    // last samples are no longer the part's before)
    if (st_keep)
      le_push(n, per, M0, h0, dl != 0, K != nullptr, P, st, erow[(h - 1) % ner], erow[(h - 2) % ner], rrow[(h - 1) & 1], kre.data(), krr.data());
    else if (st_on && le_n)
      le_free_col(le_rec(1));
    aeb.Quit(), kre.Quit(), arb.Quit(), krr.Quit();
    esb.Quit();
    sb.Quit(), rsb.Quit(), offs.Quit(), ksb.Quit(), k2b.Quit(), lsb.Quit(), lsx.Quit(), mmt.Quit();
#undef LL_IX
#undef LL_XX
  }

  // compressing (version 11): whether the kept image's samples are to be
  // context (T the kept sample in a sample's place), where predictions
  // from them would err less than LL_TK/32 as much in blocks (a camera's
  // tiles, a pan, slices far apart: 0.985 to 1; frames that gain 0 to 0.95)
  template <class JI>
  int ll_tmp_pick(const JI& ji, short** pl) {
    // per block of 8x8 samples (every other row of blocks), the least sum
    // of errors of the median predictor, W and N against that with T, W +
    // T - TW, N + T - TN and the median plus T less the kept median too
    u64 es = 0, ea = 0;
    for (int c = 0; c < ji.nc; c++) {
      if (!ji.ll_coded[c]) continue;
      const int w = ji.bw[c], h = ji.bh[c];
      const sz st = (sz)ji.pw[c];
      const word *P = (const word*)pl[c], *Q = (const word*)lk[c];
      auto med = [](i32 W, i32 N, i32 NW) -> i32 {
        const i32 mx = W > N ? W : N, mn = W < N ? W : N;
        return NW >= mx ? mn : NW <= mn ? mx : W + N - NW;
      };
      for (int by = 1; by + 8 <= h; by += 16)
        for (int bx = 1; bx + 8 <= w; bx += 8) {
          u32 e[7] = {0, 0, 0, 0, 0, 0, 0};
          for (int y = by; y < by + 8; y++)
            for (int x = bx; x < bx + 8; x++) {
              const sz o = (sz)y * st + (sz)x;
              const i32 v = P[o], W = P[o - 1], N = P[o - st], NW = P[o - st - 1];
              const i32 T = Q[o], TW = Q[o - 1], TN = Q[o - st], TNW = Q[o - st - 1];
              const i32 m = med(W, N, NW);
              e[0] += q_abs(v - m), e[1] += q_abs(v - W), e[2] += q_abs(v - N);
              e[3] += q_abs(v - T), e[4] += q_abs(v - W - T + TW), e[5] += q_abs(v - N - T + TN);
              e[6] += q_abs(v - m - T + med(TW, TN, TNW));
            }
          u32 s0 = e[0] < e[1] ? e[0] : e[1];
          s0 = s0 < e[2] ? s0 : e[2];
          u32 a0 = s0;
          for (int k = 3; k < 7; k++) a0 = e[k] < a0 ? e[k] : a0;
          es += s0, ea += a0;
        }
    }
#ifdef LL_TDBG
    fprintf(stderr, "ll_tmp_pick: spatial %llu with the kept %llu ratio %.3f\n", (unsigned long long)es, (unsigned long long)ea, es ? (double)ea / es : 0.0);
#endif
    return ea * 32 < es * (u64)LL_TK;
  }

  // (version 107) the map of the values the coded samples take that the
  // compressor picks: those values in order (vmap), their count returned,
  // or 0 (none) unless they are at least two, have eight samples each on
  // average (the map would cost about what it saves: noise) and are sparse
  // where the samples are: within 16 steps (of the low bits zero in every sample) of a
  // sample's value, fewer than a quarter of the values taken, on average
  // over the samples (an image whose values are dense but for a few far
  // off keeps its values)
  template <class JI>
  static u32 ll_vmap(const JI& ji, short** pl, const int* cs, int n, Buf<u16>& vmap) {
    Buf<u32> hist;
    hist.Init();
    hist.resize(0x10001);
    memset(hist.data(), 0, 0x10001 * sizeof(u32));
    u32 o = 0;
    u64 tot = 0;
    for (int i = 0; i < n; i++) {
      const int c = cs[i], w = ji.bw[c], h = ji.bh[c], hr = ji.ll_rows(c);
      for (int y = 0; y < hr; y++) {
        const word* r = (const word*)pl[c] + (sz)y * ji.pw[c];
        for (int x = 0; x < w; x++) hist[r[x]]++, o |= r[x];
      }
      hist[0] += (u32)((u64)w * (h - hr));  // (the rows below a cut's: zero)
      tot += (u64)w * h;
    }
    u32 d = 0, mx = 0;
    for (u32 v = 0; v < 0x10000; v++)
      if (hist[v]) d++, mx = v;
    const int tz = o ? __builtin_ctz(o) : 0;
    if (d < 2 || tot < (u64)d * 8 || (u64)d * 4 > (u64)(mx >> tz) + 1) {
      hist.Quit();
      return 0;
    }
    // (cum[k]: the values taken among the steps below k)
    const u32 ns = (mx >> tz) + 1;
    Buf<u32> cum;
    cum.Init();
    cum.resize(ns + 1);
    cum[0] = 0;
    for (u32 k = 0; k < ns; k++) cum[k + 1] = cum[k] + (hist[k << tz] ? 1 : 0);
    u64 den = 0;  // (the samples' density, 2^16 a value taken at every step)
    for (u32 k = 0; k < ns; k++) {
      const u32 cnt = hist[k << tz];
      if (!cnt) continue;
      const u32 lo = k > 16 ? k - 16 : 0, hi = k + 16 < ns - 1 ? k + 16 : ns - 1;
      den += (u64)cnt * (((u64)(cum[hi + 1] - cum[lo]) << 16) / (hi - lo + 1));
    }
    cum.Quit();
    if (den / tot * 4 >= 0x10000) {
      hist.Quit();
      return 0;
    }
    vmap.resize(d);
    for (u32 v = 0, k = 0; v < 0x10000; v++)
      if (hist[v]) vmap[k++] = (u16)v;
    hist.Quit();
    return d;
  }
  // the map coded (each value's distance from the one before: whether it
  // is the distance before, else ctl(kCtlLlMapG)) and the compressor's
  // samples made its indices
  template <class JI>
  void ll_vmap_code(const JI& ji, short** pl, const int* cs, int n, Buf<u16>& vmap, u32 nmap) {
    if (!ENC) vmap.resize(nmap);
    i32 prev = -1;
    u32 g0 = 0x7FFFFFFF, ps = 1u << 15;
    for (u32 k = 0; k < nmap; k++) {
      u32 g = ENC ? (u32)(vmap[k] - prev - 1) : 0;
      int same = ENC && g == g0;
      if (k) {
        const int p12 = (int)(ps >> 4) < 1 ? 1 : (int)(ps >> 4) > 4095 ? 4095 : (int)(ps >> 4);
        same = tc_bit(this, p12, same);
        ps += same ? (65535 - ps) >> 4 : 0u - (ps >> 4);
      }
      if (same)
        g = g0;
      else
        g = (u32)this->ctl(kCtlLlMapG, g);
      if (g > 0xFFFF || prev + 1 + (i64)g > 0xFFFF) err_raise("corrupt stream: a lossless image's map past 2^16");
      prev += 1 + (i32)g, g0 = g;
      vmap[k] = (u16)prev;
    }
    if (!ENC) return;
    Buf<u16> inv;
    inv.Init();
    inv.resize(0x10000);
    for (u32 k = 0; k < nmap; k++) inv[vmap[k]] = (u16)k;
    for (int i = 0; i < n; i++) {
      const int c = cs[i], w = ji.bw[c], h = ji.bh[c];
      for (int y = 0; y < h; y++) {
        word* r = (word*)pl[c] + (sz)y * ji.pw[c];
        for (int x = 0; x < w; x++) r[x] = inv[r[x]];
      }
    }
    inv.Quit();
  }

  // (version 105) the coded samples plus off, modulo 2^16
  template <class JI>
  static void ll_add(const JI& ji, short** pl, const int* cs, int n, u32 off) {
    for (int i = 0; i < n; i++) {
      const int c = cs[i], w = ji.bw[c], h = ji.bh[c];
      for (int y = 0; y < h; y++) {
        word* r = (word*)pl[c] + (sz)y * ji.pw[c];
        for (int x = 0; x < w; x++) r[x] = (word)(r[x] + off);
      }
    }
  }
  // the offset the compressor adds to the coded samples: 0 unless one is
  // above the frame's precision (a damaged image's), then the one that
  // starts them after the widest range of values few have (2^-14 of them
  // at most in each step of 256, circular: those the decoder misread
  // itself, spread over every value), if that leaves the others fewer
  // bits; nb, the bits they then use
  template <class JI>
  static u32 ll_off(const JI& ji, short** pl, const int* cs, int n, int& nb) {
    u64 hist[256] = {}, tot = 0;
    u32 mx = 0;
    for (int i = 0; i < n; i++) {
      const int c = cs[i], w = ji.bw[c], h = ji.bh[c], hr = ji.ll_rows(c);
      for (int y = 0; y < hr; y++) {
        const word* r = (const word*)pl[c] + (sz)y * ji.pw[c];
        for (int x = 0; x < w; x++) hist[r[x] >> 8]++, mx = r[x] > mx ? r[x] : mx;
      }
      hist[0] += (u64)w * (h - hr);  // (the rows below a cut's: zero)
      tot += (u64)w * h;
    }
    const u32 lim = 1u << (ji.prec - ji.llpt[cs[0]]);
    if (mx < lim) return 0;
    const u64 few = tot >> 14;
    int best = 0, at = 0;  // (the widest run of few, circular, and where it ends)
    for (int b = 0; b < 256; b++) {
      if (hist[b] > few) continue;
      int l = 0;
      while (l < 256 && hist[(b + l) & 255] <= few) l++;
      if (l > best) best = l, at = (b + l) & 255;
      if (l == 256) return 0;
    }
    if (!best || !at) return 0;
    const u32 off = (0x10000 - ((u32)at << 8)) & 0xFFFF, top = (u32)(256 - best) << 8;  // (the samples then below top)
    nb = 32 - __builtin_clz(top - 1);
    return nb < 32 - __builtin_clz(mx) ? off : 0;
  }
  // the OR of the group's samples
  static u32 ll_or(word* const* P, const sz* st, int n, int w, int h) {
    u32 o = 0;
    for (int i = 0; i < n; i++)
      for (int y = 0; y < h; y++) {
        const word* r = P[i] + (sz)y * st[i];
        for (int x = 0; x < w; x++) o |= r[x];
      }
    return o;
  }
  // the mosaic's period the compressor picks: of 1 to 4 (at most its row),
  // the one whose samples differ least from the one that far to the left,
  // over every 8th row, n unless another is 1/16 less
  static int ll_period(word* const* P, const sz* st, int n, int w, int h) {
    const int M = w * n;
    u64 s[5] = {};
    for (int y = 0; y < h; y += 8)
      for (int X = 4; X < M; X++) {
        const i32 v = P[X % n][(sz)y * st[X % n] + X / n];
        for (int q = 1; q <= 4; q++) {
          const int Y = X - q;
          s[q] += q_abs(v - (i32)P[Y % n][(sz)y * st[Y % n] + Y / n]);
        }
      }
    int best = n;
    for (int q = 1; q <= 4 && q <= M; q++)
      if (s[q] < s[best] && s[q] * 16 < s[n] * 15) best = q;
    return best;
  }

  // the row the compressor reads the group's samples in: of the mosaic's
  // row M0 and its halves, thirds and quarters (whole periods and
  // components, at least 512 samples: a texture that repeats along the row
  // passes the test below in a DNG's tile), the shortest that is a row of
  // the image: with which W + N - NW (N that far back) predicts every 61st
  // sample with less than 4/5 of the error it has with N two periods aside;
  // M0 if none is (the 350D's CR2: half of it, two rows of the sensor in a
  // row of the image). The samples from te on are all one value (a cut
  // image's rows below its scans': nothing to sum where every sample a
  // term takes is of those)
  static int ll_row(word* const* P, const sz* st, int n, int w, int h, int per, u64 te) {
    const int M0 = w * n;
    const u64 T = (u64)M0 * (u64)h;
    auto at = [&](u64 t) -> i32 {
      const int X = (int)(t % (u64)M0);
      return (i32)P[X % n][(sz)(t / (u64)M0) * st[X % n] + (sz)(X / n)];
    };
    int best = M0;
    for (int f = 2; f <= 4; f++) {
      const int D = M0 / f;
      if (M0 % f || D % n || D % per || D < 512) continue;
      u64 s = 0, sm = 0;  // (N that far back; two periods aside)
      const u64 e = Min(T, te + (u64)D + (u64)3 * per);
      for (u64 t = (u64)D + (u64)3 * per; t < e; t += 61) {
        const i32 v = at(t), W = at(t - per);
        s += q_abs(v - (W + at(t - D) - at(t - D - per)));
        sm += q_abs(v - (W + at(t - D - 2 * per) - at(t - D - 3 * per)));
      }
      if (s * 5 < sm * 4) best = D;
    }
    return best;
  }

  // the scale of a prediction from luma (or the first chroma): num / den
  // in Q16, clamped to +-2^20 (komla-jpeg's 128-bit product: here both are
  // shifted until num * 65536 fits)
  static i64 cfl_scale(i64 num, i64 den) {
    while (num > ((i64)1 << 46) || num < -((i64)1 << 46)) num /= 2, den /= 2;
    if (den == 0) den = 1;
    i64 s = num * 65536 / den;
    return q_clamp<i64>(s, -((i64)1 << 20), (i64)1 << 20);
  }
};
