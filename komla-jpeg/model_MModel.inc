// model: struct MModel, included by komla-jpeg.cpp inside namespace kj.

struct MModel {
  const Tables* t = nullptr;
  Arr<Arr<i32, 8>, 8> b{};
  Arr<CtxTable, 16> tabs;
  Arr<CtxTable, 5> nzt;
  Arr<Mixer, 4> m;
  Mixer mf;
  Apm apm1;
  Apm apm2;
  Apm apm3;
  Arr<i32, M_NIN> x{};
  Arr<usize, 3> sel{};
  Arr<usize, 2> actx{};
  Mixer nzm;
  Apm nzapm;
  SliceMut<u32> dyn_t;
  usize dyn_base = 0;
  usize dyn_idx = 0;
  i32 pred8 = 0;
  /// parametric model of the current value: logistic with centre `pmu8` and scale `ps8`
  /// (1/8 quantization steps); `ps8 == 0` disables it
  i32 pmu8 = 0;
  i32 ps8 = 0;
  /// stretched probability of the current decision under the parametric model (logistic)
  i32 pin = 0;
  /// the same under a Laplace distribution with the same centre
  i32 pin2 = 0;
  /// exp(-i/256) * 65536 for the Laplace distribution
  SliceMut<u32> lap;
  /// 7x7 coefficients predicted by online least squares (per class and position) from the
  /// blocks above and to the left, the corner blocks, the coefficients of this block already
  /// coded in the same row and column, and for chroma the predictions from luma / Cb
  SliceMut<Ols> ls;
  SliceMut<Feats> ls_feats;
  SliceMut<i32> ls_err;
  /// prediction for the sign decision (defaults to `pred8`)
  i32 spred8 = 0;
  SliceMut<Arr<i32, 7> > edge_err;
  /// edge coefficients predicted by online least squares (per class, edge and position)
  SliceMut<Ols> els;
  SliceMut<Feats> els_feats;
  Arr<Arr<i32, 6>, 2> dc_err{};
  /// DC predicted by online least squares from the DC predictors and the neighbours' DC
  SliceMut<Ols> dls;
  Arr<Arr<i64, 4>, 4> gcfl{};
  Vec<Plane> planes;
  /// a value of 2^15 or more (beyond the 14 exponent steps of `value`) was coded: the output
  /// cannot be decoded
  bool overflow = false;

  #include "model_MModel_new_.inc"

  /// Whether every value coded so far was representable (see `overflow`).
  bool ok() const {
    return !this->overflow;
  }

  /// Restricts coding of component `ci` to the blocks that the scans actually cover.
  void set_extent(usize ci, Pair<usize, usize> dc, Pair<usize, usize> ac) {
    Plane& p = this->planes[ci];
    p.dc_w = min<usize>(dc.first, p.w);
    p.dc_h = min<usize>(dc.second, p.h);
    p.ac_w = min<usize>(ac.first, p.w);
    p.ac_h = min<usize>(ac.second, p.h);
  }

  /// Selects the decision context for `slot` from the signed distance `d` (1/8 units) between
  /// the prediction and the decision's threshold.
  KJ_INLINE void set_dyn(usize slot, i64 d) {
    this->dyn_idx = this->dyn_base+(slot*DYN_B+dbucket(d))*DYN_C;
  }

  template <class C>
  KJ_INLINE u32 bit(C& coder, usize slot, u32 bit) {
    const Tables& t = *this->t;
    for( usize i = 0; i<NCTX; i++ ) {
      this->x[i] = t.stretch(this->tabs[i].p(slot));
    }
    this->x[NCTX] = t.stretch(ctr_p16(this->dyn_t[this->dyn_idx]));
    this->x[NCTX+1] = 256;
    this->x[NCTX+2] = this->pin;
    this->x[NCTX+3] = this->pin2;
    i32 d0 = this->m[0].mix(this->x, this->sel[0]*SLOTS+slot, t);
    i32 d1 = this->m[1].mix(this->x, this->sel[1]*SLOTS+slot, t);
    i32 d2 = this->m[2].mix(this->x, this->sel[2]*SLOTS+slot, t);
    usize s3 = (this->dyn_base/(SLOTS*DYN_B*DYN_C))*16+(usize)clamp<i32>((this->pin+2048)>>8, 0, 15);
    i32 d3 = this->m[3].mix(this->x, s3*SLOTS+slot, t);
    const Arr<i32, 5> y = {d0, d1, d2, d3, 256};
    i32 df = this->mf.mix(y, slot*8+this->sel[0], t);
    u32 p0 = t.squash(df);
    u32 pa = this->apm1.pp(df, this->actx[0]*SLOTS+slot);
    u32 pc = this->apm2.pp(df, this->actx[1]*SLOTS+slot);
    usize part = this->dyn_base/(SLOTS*DYN_B*DYN_C);
    u32 pd = this->apm3.pp(df, (part*32+(usize)clamp<i32>((this->pin+2048)>>7, 0, 31))*SLOTS+slot);
    u32 p = clamp_p((p0+pa+pc+pd)>>2);
    u32 b = coder.code(bit, p);
    const Arr<u32, 1024>& r = t.recip;
    for( usize i = 0; i<NCTX; i++ ) {
      this->tabs[i].update(slot, b, r);
    }
    ctr_update(this->dyn_t[this->dyn_idx], b, 255, r);
    this->m[0].update(this->x, b);
    this->m[1].update(this->x, b);
    this->m[2].update(this->x, b);
    this->m[3].update(this->x, b);
    this->mf.update(y, b);
    this->apm1.update(b);
    this->apm2.update(b);
    this->apm3.update(b);
    return b;
  }

  /// Logistic CDF of the parametric model at x8 (1/8 units), 16-bit.
  KJ_INLINE i64 cdf(i64 x8, usize kind) const {
    if( kind==0 ) {
      i32 d = (i32)clamp<i64>((x8-(i64)this->pmu8)*256/(i64)this->ps8, -2047, 2047);
      return (i64)this->t->squash(d);
    } else {
      i64 d = clamp<i64>((x8-(i64)this->pmu8)*256/(i64)this->ps8, -4095, 4095);
      if( d<0 ) {
        return (i64)(this->lap[(usize)(-d)]>>1);
      } else {
        return 65536-(i64)(this->lap[(usize)d]>>1);
      }
    }
  }

  /// Parametric probability mass of |value| in [a, b) (b = None: unbounded), a >= 1.
  KJ_INLINE i64 mass(i64 a, Option<i64> b, usize kind) const {
    i64 hp, ln;
    if( b.has_value() ) {
      hp = this->cdf(8**b-4, kind);
      ln = this->cdf(-8**b+4, kind);
    } else {
      hp = 65536;
      ln = 0;
    }
    return (hp-this->cdf(8*a-4, kind))+(this->cdf(-8*a+4, kind)-ln);
  }

  KJ_INLINE i32 stretch_ratio(i64 num, i64 den) const {
    if( den<=0 ) {
      return 0;
    } else {
      return this->t->stretch((u32)clamp<i64>((num<<16)/den, 32, 65504));
    }
  }

  /// Sets the parametric inputs for the decision "|value| in [a, b)" given "|value| in [lo, b)".
  KJ_INLINE void set_param(i64 a, i64 lo, Option<i64> b) {
    this->pin = this->stretch_ratio(this->mass(a, b, 0), lo==0 ? (i64)65536 : this->mass(lo, b, 0));
    this->pin2 = this->stretch_ratio(this->mass(a, b, 1), lo==0 ? (i64)65536 : this->mass(lo, b, 1));
  }

  #include "model_MModel_value.inc"

  /// Codes a count 0..=63 (6 bits, binary tree) with the count tables.
  template <class C>
  u32 count(C& coder, u32 n, const Arr<u32, 5>& hs, u32 max, usize sel, usize actx) {
    const Tables& t = *this->t;
    for( usize i = 0; i<5; i++ ) {
      this->nzt[i].set(hs[i]);
    }
    u32 bits = 32-lz32(max);
    usize node = 1;
    for( u32 b = bits; b-->0; ) {
      u32 bit = (n>>b)&1;
      Arr<i32, 6> x{};
      for( usize i = 0; i<5; i++ ) {
        x[i] = t.stretch(this->nzt[i].p(node));
      }
      x[5] = 256;
      i32 d = this->nzm.mix(x, sel*64+node, t);
      u32 pa = this->nzapm.pp(d, (actx&31)*64+node);
      u32 p = clamp_p((t.squash(d)+pa)>>1);
      u32 got = coder.code(bit, p);
      for( usize i = 0; i<5; i++ ) {
        this->nzt[i].update(node, got, t.recip);
      }
      this->nzm.update(x, got);
      this->nzapm.update(got);
      node = (node<<1)|(usize)got;
    }
    return (u32)node&(((u32)1<<bits)-1);
  }

  /// Codes one stripe of all components. `planes[ci]` holds the coefficients of rows
  /// `rows[ci]` of component `ci` (`pw * rows * 64`, natural order); when decoding they are
  /// written.
  template <class C>
  void code(C& coder, SliceMut<SliceMut<i16> > planes, const FnRef<void(f32)>& progress) {
    usize total = 0;
    for( const Plane& p : this->planes ) {
      total += p.w*p.h;
    }
    total = max<usize>(total, 1);
    usize done = 0;
    i32 lr0 = LR;
    i32 boost = LR_BOOST;
    usize span = LR_BOOST_BLOCKS;
    for( usize ci = 0; ci<this->planes.size(); ci++ ) {
      usize w = this->planes[ci].w, h = this->planes[ci].h;
      for( usize by = 0; by<h; by++ ) {
        // mixers learn faster at the start of a stripe
        i32 lr = lr0+(boost*(i32)sat_sub<usize>(span, done))/(i32)span;
        for( Mixer& m : this->m ) {
          m.set_lr(lr);
        }
        for( usize bx = 0; bx<w; bx++ ) {
          this->code_block(coder, planes, ci, bx, by);
        }
        done += w;
        if( by%8==7 ) {
          progress((f32)done/(f32)total);
        }
      }
    }
    progress(1.0f);
  }

  #include "model_MModel_code_block.inc"

  /// Forward DCT of 8x8 pixels (x8 units) into dequantized coefficient units.
  Arr<i64, 64> fdct(const Arr<i32, 64>& px) const {
    const Arr<Arr<i32, 8>, 8>& b = this->b;
    Arr<i64, 64> tmp{};
    for( usize y = 0; y<8; y++ ) {
      for( usize u = 0; u<8; u++ ) {
        i64 s = 0;
        for( usize x = 0; x<8; x++ ) {
          s += (i64)b[x][u]*(i64)px[y*8+x];
        }
        tmp[y*8+u] = s;
      }
    }
    Arr<i64, 64> out{};
    for( usize v = 0; v<8; v++ ) {
      for( usize u = 0; u<8; u++ ) {
        i64 s = 0;
        for( usize y = 0; y<8; y++ ) {
          s += (i64)b[y][v]*tmp[y*8+u];
        }
        out[v*8+u] = (s+((i64)1<<28))>>29;
      }
    }
    return out;
  }

  /// Predictions of edge coefficient `i` (row 0 if `edge == 0`, else column 0) of `cur` from
  /// neighbour `nb`, in 1/8 of the quantization step: plain continuity at the boundary, and
  /// continuity of linearly extrapolated values.
  Pair<i32, i32> edge_pred(const Arr<i16, 64>& cur, const Arr<i16, 64>& nb, usize edge, usize i, const Arr<i32, 64>& q) const {
    const Arr<Arr<i32, 8>, 8>& b = this->b;
    auto at = [edge, &q](const Arr<i16, 64>& blk, usize f, usize g) -> i64 {
                // coefficient with frequency f along the edge and g across it
                usize n = edge==0 ? g*8+f : f*8+g;
                return (i64)blk[n]*(i64)q[n];
              };
    i64 nb7 = 0;
    i64 nb6 = 0;
    i64 c0 = 0;
    i64 c1 = 0;
    for( usize g = 0; g<8; g++ ) {
      i64 nv = at(nb, i, g);
      nb7 += (i64)b[7][g]*nv;
      nb6 += (i64)b[6][g]*nv;
      if( g>0 ) {
        i64 cv = at(cur, i, g);
        c0 += (i64)b[0][g]*cv;
        c1 += (i64)b[1][g]*cv;
      }
    }
    usize n0 = edge==0 ? i : i*8;
    i64 den = (i64)b[0][0]*(i64)q[n0];
    i64 p1 = (nb7-c0)*8/den;
    i64 ext_nb = nb7+(nb7-nb6)/2;
    i64 ext_c = c0+(c0-c1)/2;
    i64 p2 = (ext_nb-ext_c)*8/den;
    return {(i32)clamp<i64>(p1, -((i64)1<<20), (i64)1<<20), (i32)clamp<i64>(p2, -((i64)1<<20), (i64)1<<20)};
  }

  /// Dequantized inverse DCT, in 1/8 pixel units, with or without DC.
  Arr<i32, 64> idct(const Arr<i16, 64>& blk, const Arr<i32, 64>& q, bool with_dc) const {
    const Arr<Arr<i32, 8>, 8>& b = this->b;
    Arr<i64, 64> tmp{};
    for( usize v = 0; v<8; v++ ) {
      for( usize x = 0; x<8; x++ ) {
        i64 s = 0;
        for( usize u = 0; u<8; u++ ) {
          usize n = v*8+u;
          if( n==0&&!with_dc ) {
            continue;
          }
          s += (i64)b[x][u]*((i64)blk[n]*(i64)q[n]);
        }
        tmp[v*8+x] = s;
      }
    }
    Arr<i32, 64> out{};
    for( usize y = 0; y<8; y++ ) {
      for( usize x = 0; x<8; x++ ) {
        i64 s = 0;
        for( usize v = 0; v<8; v++ ) {
          s += (i64)b[y][v]*tmp[v*8+x];
        }
        out[y*8+x] = (i32)clamp<i64>((s+((i64)1<<22))>>23, -((i64)1<<24), (i64)1<<24);
      }
    }
    return out;
  }
};
