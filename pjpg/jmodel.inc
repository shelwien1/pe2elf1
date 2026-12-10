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

struct JPlane {
  int w, h;           // blocks (whole MCUs)
  i32 q[64];          // natural order, at least 1
  bool luma;
  int sx, sy;         // luma blocks per block, across and down
  bool dc_coded, ac_coded;
  int dc_w, dc_h, ac_w, ac_h;
  // a cut image (j_cut_mcu()): a block no scan reached is not coded
  bool cut_on, cut_inter, cut_dc, cut_ac;
  int cut_hs, cut_vs, cut_mx, cut_bw;
  u64 cut_k;
  short* coef;        // the plane, natural order
  u8* nz77;           // per block
  // per block of two rows (by & 1)
  i16 (*border)[32];  // pixels (x8, level shifted) of rows 7 and 6, columns 7 and 6
  i16* dcres;         // the DC residual
  u8 (*eerr)[14];     // the edges' blended predictions' errors
  u64* mask;          // nonzeros by zigzag position
  u16* act;           // the sum of the absolute AC values
  i64 (*cfl)[4];      // chroma: sums for the scales from luma and the first chroma
  INLINE int ri(int bx, int by) const { return (by & 1) * w + bx; }
};

#ifndef PJ_CAPMIN
#define PJ_CAPMIN 10
#endif
#ifndef PJ_CAPD
#define PJ_CAPD 0
#endif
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
  i32 edge_err[3 * 2 * 8][7];
  i32 dc_err[2][6];
  i64 gcfl[4][4];
  u64 nblocks;  // blocks coded (the mixers' rate)
  int capb;     // the tables' rows: at most 2^capb (jv_fam::cap())
  bool fits_on;  // the fits made (fits_init(), at the first image: an
                 // archive of bytes alone needs none of their 800 KB)
  // --- the part's
  JPlane pl[4];
  int npl;

  void Init() {
    M::Init();
    fits_on = false;
    for (int i = 0; i < 3 * 2 * 8; i++)
      for (int j = 0; j < 7; j++) edge_err[i][j] = 256;
    for (int i = 0; i < 2; i++)
      for (int j = 0; j < 6; j++) dc_err[i][j] = 256;
    memset(gcfl, 0, sizeof gcfl);
    nblocks = 0;
    capb = 0;
    npl = 0;
  }
  void fits_init() {
    for (int i = 0; i < 2 * 49; i++) j_ls_feats(lsf[i], i / 49, i % 49), ls[i].Init(lsf[i].n), ls_err[i] = 256;
    for (int i = 0; i < 2 * 2 * 8; i++) {
      j_edge_feats(elsf[i], i / 16, (i / 8) % 2, i % 8 ? i % 8 : 1);
      els[i].Init(elsf[i].n);
    }
    for (int i = 0; i < 2; i++) dls[i].Init(10);
    fits_on = true;
  }
  void Quit() {
    if (fits_on) {
      for (auto& f : ls) f.Quit();
      for (auto& f : els) f.Quit();
      for (auto& f : dls) f.Quit();
      fits_on = false;
    }
    M::Quit();
  }

  // --- the part's planes
  template <class JI>
  void planes_open(const JI& ji, short** coef) {
    if (!fits_on) fits_init();
    npl = ji.nc;
    // the tables' size from the image's (as komla-jpeg; a cut image's from
    // the blocks its scans reached), never shrinking
    u64 total = 0;
    for (int c = 0; c < npl; c++) total += ji.reached(c);
    int b = 64 - __builtin_clzll(total ? total : 1) + PJ_CAPD;
    b = b < PJ_CAPMIN ? PJ_CAPMIN : b > 16 ? 16 : b;
    if (b > capb) capb = b, this->v_ac.cap(b), this->v_ed.cap(b), this->v_dc.cap(b);
    for (int c = 0; c < npl; c++) {
      JPlane& p = pl[c];
      p.w = ji.pw[c], p.h = ji.ph[c];
      // (a coefficient coded shifted right by sh: its step 2^sh times larger)
      for (int k = 0; k < 64; k++) p.q[k] = (ji.q[c][k] > 0 ? ji.q[c][k] : 1) << ji.sh[c][k];
      p.luma = c == 0;
      p.sx = ji.hs[0] / ji.hs[c] > 1 ? ji.hs[0] / ji.hs[c] : 1;
      p.sy = ji.vs[0] / ji.vs[c] > 1 ? ji.vs[0] / ji.vs[c] : 1;
      p.dc_coded = ji.dc_coded[c], p.ac_coded = ji.ac_coded[c];
      p.dc_w = ji.dc_w(c) < p.w ? ji.dc_w(c) : p.w;
      p.dc_h = ji.dc_h(c) < p.h ? ji.dc_h(c) : p.h;
      p.ac_w = ji.ac_w(c) < p.w ? ji.ac_w(c) : p.w;
      p.ac_h = ji.ac_h(c) < p.h ? ji.ac_h(c) : p.h;
      p.cut_on = ji.cut, p.cut_inter = ji.cut_inter, p.cut_dc = ji.cut_dc[c], p.cut_ac = ji.cut_ac[c];
      p.cut_hs = ji.hs[c], p.cut_vs = ji.vs[c], p.cut_mx = ji.hs[c] ? ji.pw[c] / ji.hs[c] : 0, p.cut_bw = ji.bw[c];
      p.cut_k = ji.cut_mcus;
      p.coef = coef[c];
      sz n = (sz)p.w * p.h, r = (sz)p.w * 2;
      p.nz77 = (u8*)mem_alloc(n);
      memset(p.nz77, 0, n);
      p.border = (i16(*)[32])mem_alloc(r * sizeof *p.border);
      p.dcres = (i16*)mem_alloc(r * sizeof *p.dcres);
      p.eerr = (u8(*)[14])mem_alloc(r * sizeof *p.eerr);
      p.mask = (u64*)mem_alloc(r * sizeof *p.mask);
      p.act = (u16*)mem_alloc(r * sizeof *p.act);
      p.cfl = (i64(*)[4])mem_alloc(r * sizeof *p.cfl);
    }
  }
  void planes_close() {
    for (int c = 0; c < npl; c++) {
      JPlane& p = pl[c];
      mem_free(p.nz77), mem_free(p.border), mem_free(p.dcres), mem_free(p.eerr);
      mem_free(p.mask), mem_free(p.act), mem_free(p.cfl);
    }
    npl = 0;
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
    code_planes(ji, coef);
    if (ji.shifted) planes_shift(ji, coef, true);
  }
  template <class JI>
  void code_planes(const JI& ji, short** coef) {
    planes_open(ji, coef);
    for (int c = 0; c < npl; c++)
      for (int by = 0; by < pl[c].h; by++) {
        this->v_ac.boost(nblocks), this->v_ed.boost(nblocks), this->v_dc.boost(nblocks);
        for (int bx = 0; bx < pl[c].w; bx++) code_block(c, bx, by);
        nblocks += (u64)pl[c].w;
      }
    planes_close();
  }

  // a count of nonzeros: 6 bits (the interior) or 3 (an edge)
  template <class F, class D>
  u32 count(F& f, const D& d, int nbits, u32 v) {
    tcx X;
    f.make(d, X);
    f.select(X);
    v = (u32)this->tree(f, nbits, ENC ? (int)v : 0);
    this->tc_syms[this->tc_stage]++;
    return v;
  }

  void code_block(int ci, int bx, int by) {
    static const short zero[64] = {};
    JPlane& P = pl[ci];
    const int w = P.w, sx = P.sx, sy = P.sy;
    const bool luma = P.luma;
    const sz bi = (sz)by * w + bx;
    short* cur = P.coef + bi * 64;
    const bool has_a = by > 0, has_l = bx > 0;
    const short* a = has_a ? cur - (sz)w * 64 : zero;
    const short* l = has_l ? cur - 64 : zero;
    const short* al = has_a && has_l ? cur - (sz)w * 64 - 64 : zero;
    const short* ar = has_a && bx + 1 < w ? cur - (sz)w * 64 + 64 : zero;
    const int ra = has_a ? P.ri(bx, by - 1) : 0, rl = has_l ? P.ri(bx - 1, by) : 0, rc = P.ri(bx, by);
    bool dead_ac = false, dead_dc = false;  // a cut image's block past the cut
    if (P.cut_on) {
      if (j_cut_mcu(P.cut_inter, P.cut_hs, P.cut_vs, P.cut_mx, P.cut_bw, bx, by) >= P.cut_k)
        dead_ac = P.cut_ac, dead_dc = P.cut_dc;
      // no scan reached it: zero, coded as nothing, and what later blocks
      // read of it zero
      if (!(P.ac_coded && !dead_ac && bx < P.ac_w && by < P.ac_h) && !(P.dc_coded && !dead_dc && bx < P.dc_w && by < P.dc_h)) {
        memset(cur, 0, 64 * sizeof *cur);
        P.nz77[bi] = 0, P.dcres[rc] = 0, P.mask[rc] = 0, P.act[rc] = 0;
        memset(P.eerr[rc], 0, sizeof P.eerr[rc]), memset(P.border[rc], 0, sizeof P.border[rc]);
        if (!luma) memset(P.cfl[rc], 0, sizeof P.cfl[rc]);
        return;
      }
    }
    const i32* q = P.q;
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
    const bool has_cc = ci == 2 && pl[1].w == w && pl[1].h == P.h;
    if (!luma) {
      const JPlane& lp = pl[0];
      u32 cnt = 0;
      i32 px[64] = {};
      for (int dy = 0; dy < sy; dy++)
        for (int dx = 0; dx < sx; dx++) {
          int x = bx * sx + dx, y = by * sy + dy;
          if (x >= lp.w || y >= lp.h) continue;
          sz li = (sz)y * lp.w + x;
          lnz += lp.nz77[li];
          const short* lb = lp.coef + li * 64;
          for (int k = 1; k < 64; k++) lact += q_abs(lb[k]);
          i32 lpix[64];
          j_idct(lb, lp.q, lpix);
          i32 dc8 = (i32)lb[0] * lp.q[0];
          for (int yy = 0; yy < 8; yy++)
            for (int xx = 0; xx < 8; xx++)
              px[((dy * 8 + yy) / sy) * 8 + (dx * 8 + xx) / sx] += q_clamp<i32>(lpix[yy * 8 + xx] + dc8, -32768, 32767);
          cnt++;
        }
      if (cnt) {
        lnz /= cnt, lact /= cnt;
        i32 div = sx * sy;
        for (int k = 0; k < 64; k++) px[k] /= div;
        j_fdct(px, lc);
      }
      i64 own[4] = {};
      if (has_l)
        for (int j = 0; j < 4; j++) own[j] += P.cfl[rl][j];
      if (has_a)
        for (int j = 0; j < 4; j++) own[j] += P.cfl[ra][j];
      const i64* g = gcfl[ci];
      i64 a1 = cfl_scale(own[0] + g[0] / 8, own[1] + g[1] / 8 + 1);
      for (int n = 1; n < 64; n++)
        pc8[n] = (i32)q_clamp<i64>(8 * lc[n] * a1 / (65536 * (i64)q[n]), -((i64)1 << 20), (i64)1 << 20);
      if (has_cc) {
        const short* cb = pl[1].coef + bi * 64;
        for (int n = 1; n < 64; n++) cc[n] = (i64)cb[n] * pl[1].q[n];
        i64 a2 = cfl_scale(own[2] + g[2] / 8, own[3] + g[3] / 8 + 1);
        for (int n = 1; n < 64; n++)
          pr8[n] = (i32)q_clamp<i64>(8 * cc[n] * a2 / (65536 * (i64)q[n]), -((i64)1 << 20), (i64)1 << 20);
      }
    }
    const bool ac_on = P.ac_coded && !dead_ac && bx < P.ac_w && by < P.ac_h;
    const bool dc_on = P.dc_coded && !dead_dc && bx < P.dc_w && by < P.dc_h;
    const u32 nz_a = has_a ? P.nz77[bi - w] : 0, nz_l = has_l ? P.nz77[bi - 1] : 0;
    const short* blk5[5] = {a, l, al, ar, zero};
    alignas(32) i32 T[8 * 64];  // the fits' inputs (j_ls_table())
    j_ls_table(T, blk5, q, lc, cc);

    // ---- 1. the 7x7 count
    u32 nz77 = 0;
    if (ac_on) {
      this->stage(STG_NZ);
      u32 pred = has_a && has_l ? (nz_a + nz_l + 1) / 2 : has_a ? nz_a : has_l ? nz_l : lnz;
      u32 nz_al = has_a && has_l ? P.nz77[bi - w - 1] : 0;
      u32 nz_ar = has_a && bx + 1 < w ? P.nz77[bi - w + 1] : 0;
      // how many the fits expect nonzero, from the neighbours alone
      u32 npr = 0, spr = 0;
      for (int j = 0; j < 49; j++) {
        int lsi = ucls * 49 + j;
        i32 x[JF_PAD];
        j_ls_x(lsf[lsi], T, x);
        i64 s = ls[lsi].predict(x);
        int n = jz.inter[j];
        u64 pr64 = q_abs64(s) * 8 / ((u64)q[n] << 16);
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
      nz77 = count(this->f_nz, D, 6, nzt);
      if (nz77 > 49) nz77 = 49;
    }

    // ---- 2. the interior
    const u32 act_a = has_a ? P.act[ra] : 0, act_l = has_l ? P.act[rl] : 0;
    const u64 mask_a = has_a ? P.mask[ra] : 0, mask_l = has_l ? P.mask[rl] : 0;
    u32 left = nz77, rem = 49, act = 0, run = 0, last_nz = 0;
    const short* blk[5] = {a, l, al, ar, cur};
    if (left) this->stage(STG_AC);
    for (int j = 0; j < 49; j++) {
      int n = jz.inter[j];
      if (!left) {
        for (int j2 = j; j2 < 49; j2++) cur[jz.inter[j2]] = 0;
        break;
      }
      int u = n & 7, v = n >> 3;
      u32 k = jz.zz[n];
      i32 va = a[n], vl = l[n], vxl = al[n], vxr = ar[n];
      u32 wavg = ((2u * (q_abs(va) + q_abs(vl)) + q_abs(vxl) + q_abs(vxr)) * 4 + 3) / 6;
      i32 c1 = u > 1 ? cur[n - 1] : 0;
      i32 c8 = v > 1 ? cur[n - 8] : 0;
      i32 c9 = u > 1 && v > 1 ? cur[n - 9] : 0;
      i32 px = has_cc ? pr8[n] : pc8[n];
      int lsi = ucls * 49 + j;
      i32 x[JF_PAD];
      j_ls_x(lsf[lsi], T, x);
      i32 pls = j_ls8(ls[lsi].predict(x), q[n]);
      PJ_TR("L %d %d\n", j, pls);
      u32 lsconf = q_mb((u32)(ls_err[lsi] >> 5));
      if (lsconf > 7) lsconf = 7;
      i32 prev_c = j > 0 ? cur[jz.inter[j - 1]] : 0;
      u32 ta = (u32)__builtin_popcountll(mask_a >> k), tl = (u32)__builtin_popcountll(mask_l >> k);
      H_ac_v D;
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
      D.aa = (int)q_mb(act_a), D.al = (int)q_mb(act_l);
      D.pc = q_clip(prev_c, 8) + 8, D.lnz = (int)q_mb(last_nz);
      D.nb = (int)q_mb(q_abs(va) + q_abs(vl)), D.cc = (int)q_mb(q_abs(c1) + q_abs(c8));
      this->v_ac.make_select(D);
      i32 val = this->v_ac.value(cur[n], left != rem, luma ? 2 * (i32)wavg : px, pls, pls, ls_err[lsi]);
      this->tc_syms[STG_AC]++;
      cur[n] = (short)val;
      j_ls_set(T, n, val, q[n]);
      ls[lsi].update(val * q[n]);
      j_track(ls_err[lsi], 8 * val - pls);
      if (val) {
        left--, act += q_abs(val), run = 0, last_nz = q_abs(val);
      } else
        run++;
      rem--;
    }

    // ---- 3. the edges: the first row from the block above, the first
    // column from the block to the left
    u32 nze_total = 0;
    u8 eerr[14] = {};
    const int pcls = ci < 2 ? ci : 2;
    for (int edge = 0; edge < 2; edge++) {
      const bool has_n = edge == 0 ? has_a : has_l, has_s = edge == 0 ? has_l : has_a;
      const short* nb = edge == 0 ? a : l;
      const short* side = edge == 0 ? l : a;
      auto idx = [edge](int i) { return edge == 0 ? i : i * 8; };
      i32 pr[8][7] = {};
      const bool avail[7] = {has_n, has_n, has_n, has_s, !luma, has_cc, has_n || has_s};
      jblend bl[8] = {};
      u32 npred = 0, spred = 0;
      for (int i = 1; i < 8; i++) {
        int n = idx(i);
        i32 p1 = 0, p2 = 0;
        if (has_n) j_edge_pred(cur, nb, edge, i, q, p1, p2);
        int ei = (ucls * 2 + edge) * 8 + i;
        i32 x[JF_PAD];
        j_ls_x(elsf[ei], T, x);
        i32 pls = j_ls8(els[ei].predict(x), q[n]);
        pr[i][0] = p1, pr[i][1] = p2, pr[i][2] = 8 * (i32)nb[n], pr[i][3] = 8 * (i32)side[n];
        pr[i][4] = pc8[n], pr[i][5] = pr8[n], pr[i][6] = pls;
        bl[i] = j_blend(pr[i], avail, edge_err[(pcls * 2 + edge) * 8 + i], 7);
        npred += q_abs(bl[i].p) >= 4;
        spred += q_abs(bl[i].p) >> 3;
        PJ_TR("E %d %d %d %d\n", edge, i, pls, bl[i].p);
      }
      u32 nb_cnt = 0;
      if (has_n)
        for (int i = 1; i < 8; i++) nb_cnt += nb[idx(i)] != 0;
      u32 cnt = 0;
      if (ac_on) {
        this->stage(STG_NE);
        u32 ct = 0;
        if (ENC)
          for (int i = 1; i < 8; i++) ct += cur[idx(i)] != 0;
        H_ne_v D;
        D.edge = edge, D.cls = ucls, D.nz = (int)nz77, D.nbc = (int)nb_cnt, D.hn = has_n;
        D.npred = (int)npred, D.spred = (int)q_mb(spred), D.nzt = (int)nze_total, D.act = (int)q_mb(act);
        cnt = count(this->f_ne, D, 3, ct);
      }
      nze_total += cnt;
      u32 eleft = cnt;
      const u8* ea = has_a ? P.eerr[ra] : nullptr;
      const u8* el = has_l ? P.eerr[rl] : nullptr;
      if (eleft) this->stage(STG_ED);
      for (int i = 1; i < 8; i++) {
        int n = idx(i);
        if (!eleft) {
          cur[n] = 0;
          continue;
        }
        i32 p1 = pr[i][0], p2 = pr[i][1], pn = pr[i][2], ps = pr[i][3];
        i32 px = has_cc ? pr[i][5] : pr[i][4];
        i32 pbl = bl[i].p, econf = bl[i].e;
        i32 vn = nb[n];
        i32 inner = edge == 0 ? cur[n + 8] : cur[n + 1];
        u32 conf = q_mb((u32)(econf >> 5));
        if (conf > 7) conf = 7;
        u32 lconf = q_mb((u32)(ea ? ea[edge * 7 + i - 1] : 0) + (u32)(el ? el[edge * 7 + i - 1] : 0));
        H_ed_v D;
        D.ei = edge * 7 + i - 1, D.edge = edge, D.cls = ucls;
        D.left = (int)eleft, D.cnt = (int)cnt;
        D.pbl = (int)q_pb(pbl), D.pbr = q_clip(q_r8(pbl), 15) + 16, D.pbq = q_clip(pbl >> 2, 63) + 64;
        D.p1 = (int)q_pb(p1), D.p2 = (int)q_pb(p2), D.pn = (int)q_pb(pn), D.ps = (int)q_pb(ps);
        D.r1 = q_clip(q_r8(p1), 15) + 16, D.r2 = q_clip(q_r8(p2), 15) + 16;
        D.conf = (int)conf, D.lconf = (int)lconf;
        D.inn = (int)q_mb(q_abs(inner)), D.sin = q_clip(inner, 8) + 8, D.svn = q_clip(vn, 8) + 8;
        D.nz = (int)nz77, D.act = (int)q_mb(act), D.an = (int)q_mb(edge == 0 ? act_a : act_l);
        D.lpbl = luma ? D.pbl : 0, D.lact = luma ? D.act : 0;
        D.xpx = luma ? 0 : (int)q_pb(px), D.xpbl = luma ? 0 : D.pbl;
        this->v_ed.make_select(D);
        i32 p6 = pr[i][6];
        i32 val = this->v_ed.value(cur[n], eleft != (u32)(8 - i), p6, p6, p6, econf);
        this->tc_syms[STG_ED]++;
        cur[n] = (short)val;
        if (val) eleft--, act += q_abs(val);
      }
      for (int i = 1; i < 8; i++) {
        int n = idx(i);
        els[(ucls * 2 + edge) * 8 + i].update((i32)cur[n] * q[n]);
      }
      // the predictors' errors, and this block's
      i32(*errs)[7] = edge_err + (pcls * 2 + edge) * 8;
      for (int i = 1; i < 8; i++) {
        i32 v8 = 8 * (i32)cur[idx(i)];
        for (int j = 0; j < 7; j++)
          if (avail[j]) j_track(errs[i][j], v8 - pr[i][j]);
        u32 e = q_abs(v8 - bl[i].p) >> 3;
        eerr[edge * 7 + i - 1] = (u8)(e < 255 ? e : 255);
      }
    }

    // ---- 4. the DC, from the neighbours' boundary pixels and this block's AC
    i32 pix0[64];
    j_idct(cur, q, pix0);
    const i32 q0 = q[0];
    i32 dp[6] = {};
    bool dav[6] = {};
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
    }
    if (has_a || has_l) {
      i32 da = a[0], dl = l[0], dal = al[0], d;
      if (has_a && has_l) {
        i32 mx = da > dl ? da : dl, mn = da < dl ? da : dl;
        d = q_clamp<i32>(da + dl - dal, mn, mx);
      } else
        d = has_a ? da : dl;
      dp[4] = 8 * d, dav[4] = true;
      i32 b0 = j_blend(dp, dav, dc_err[ucls], 5).p;
      i32 x[12] = {dav[0] ? dp[0] : b0,
                   dav[1] ? dp[1] : b0,
                   dav[2] ? dp[2] : b0,
                   dav[3] ? dp[3] : b0,
                   dp[4],
                   has_a ? 8 * (i32)a[0] : b0,
                   has_l ? 8 * (i32)l[0] : b0,
                   has_a && has_l ? 8 * (i32)al[0] : b0,
                   has_a && bx + 1 < w ? 8 * (i32)ar[0] : b0,
                   64, 0, 0};
      for (int i = 0; i < 10; i++) x[i] = j_sat16(x[i]);
      i64 s = dls[ucls].predict(x);
      dp[5] = (i32)q_clamp<i64>((s + 32768) >> 16, -10000000, 10000000);
      dav[5] = true;
    }
    jblend pe = j_blend(dp, dav, dc_err[ucls], 6);
    const i32 pdc = pe.p, econf = pe.e;
    PJ_TR("D %d\n", pdc);
    const i32 pred_dc = q_clamp<i32>(q_r8(pdc), -32768, 32767);
    i32 mx = INT32_MIN, mn = INT32_MAX;
    for (int j = 0; j < 4; j++)
      if (dav[j]) mx = dp[j] > mx ? dp[j] : mx, mn = dp[j] < mn ? dp[j] : mn;
    const u32 spread = mx >= mn ? (u32)((i64)mx - mn) >> 3 : 0;
    i32 dcv;
    if (dc_on) {
      this->stage(STG_DC);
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
      D.d0 = q_clip(q_r8(dp[0]) - pred_dc, 15) + 16, D.d1 = q_clip(q_r8(dp[1]) - pred_dc, 15) + 16;
      D.d2 = q_clip(q_r8(dp[2]) - pred_dc, 15) + 16, D.d3 = q_clip(q_r8(dp[3]) - pred_dc, 15) + 16;
      D.d4 = q_clip(q_r8(dp[4]) - pred_dc, 15) + 16;
      D.aal = (int)q_mb(act_a + act_l);
      this->v_dc.make_select(D);
      i32 p8 = pdc - 8 * pred_dc;
      i32 r = this->v_dc.value((i32)cur[0] - pred_dc, true, p8, p8, p8, econf);
      this->tc_syms[STG_DC]++;
      i32 v = pred_dc + r;
      P.dcres[rc] = (i16)q_clamp<i32>(r, -32767, 32767);
      i32 v8 = 8 * v;
      for (int j = 0; j < 6; j++)
        if (dav[j]) j_track(dc_err[ucls][j], v8 - dp[j]);
      if (dav[5]) dls[ucls].update(v8);
      dcv = v;
    } else {
      P.dcres[rc] = 0;
      dcv = cur[0];
    }
    cur[0] = (short)dcv;

    // ---- what later blocks read
    P.nz77[bi] = (u8)nz77;
    memcpy(P.eerr[rc], eerr, 14);
    i32 dc8 = dcv * q0;
    i16* bd = P.border[rc];
    for (int i = 0; i < 8; i++) {
      bd[i] = (i16)q_clamp<i32>(pix0[56 + i] + dc8, -32768, 32767);
      bd[8 + i] = (i16)q_clamp<i32>(pix0[48 + i] + dc8, -32768, 32767);
      bd[16 + i] = (i16)q_clamp<i32>(pix0[i * 8 + 7] + dc8, -32768, 32767);
      bd[24 + i] = (i16)q_clamp<i32>(pix0[i * 8 + 6] + dc8, -32768, 32767);
    }
    u64 mask = 0;
    for (int k = 0; k < 64; k++) mask |= (u64)(cur[jpeg_natural_order[k]] != 0) << k;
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
