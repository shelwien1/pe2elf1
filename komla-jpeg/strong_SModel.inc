// strong: struct SModel, included by komla-jpeg.cpp inside namespace kj.

/// Adaptive distributions of one stripe.
struct SModel {
  STable nz_hi;
  STable nz_lo;
  SCountedBits zero;
  STable mag;
  STable nze;
  SCountedBits ezero;
  STable emag;
  SCountedBits esign;
  STable esc;
  STable dc;
  SCountedBits emant;
  SCountedBits isign;
  SCountedBits imant;
  SCountedBits csign;
  /// interior prediction weights (see NLSW)
  SliceMut<i16> lsw;
  /// recent errors of the candidate edge extrapolations (see EGS) per class, edge, position and
  /// activity
  SliceMut<Arr<u32, NEG> > eg;
  /// the same for DC (see DGS) per class, activity and side, and for the weights of the two
  /// sides (also by NOB) and of the median predictor (both also by the sides' relative activity)
  Arr<Arr<u32, NDGS>, 144> edc{};
  Arr<Arr<u32, NDG>, 24*NOB*9> edw{};
  Arr<Arr<u32, NDG>, 24*9> edm{};
  // second (and third) distributions or probabilities of the same decisions in other
  // contexts, averaged with the first
  SCountedBits ezero2;
  STable emag2;
  STable emag3;
  STable mag2;
  STable mag3;
  STable dc2;
  STable nz_hi2;
  STable nz_lo2;
  STable nze2;
  SCountedBits emant2;
  SCountedBits imant2;
  /// the weights of the means of the edge magnitudes (by class, direction, position and the
  /// extrapolation's recent error) and of the counts (by class)
  Walk emag_w;
  Walk nz_lo_w;
  Walk nze_w;

  /// A model with the learned initial distributions (flat ones while training).
  static SModel new_() {
    return SModel::build();
  }

  #include "strong_SModel_build.inc"

  /// Codes the sign of an interior value (`t` = its token, `v` the value), as agreement with
  /// the sign of the prediction `pneg` in context `ctx`, the top mantissa bit by where the
  /// predicted magnitude `pa` (1/16 steps) falls in the token's range (and by the token and the
  /// estimate bucket `nb`), and the other mantissa bits raw.
  template <class I>
  KJ_INLINE i32 irest(I& io, usize t, i32 v, usize esc_ctx, usize cls, usize ctx, bool pneg, u32 pa, usize nb) {
    u32 a = uabs32(v);
    Pair<u32, u32> range = token_range(esc, io, t, a, esc_ctx);
    u32 base = range.first, low = range.second;
    u32 flip = isign.bit(io, ctx, (u32)(v<0)^(u32)pneg);
    u32 m;
    if( low>0 ) {
      // where the prediction (1/16 steps) falls in the class and then in the chosen half
      // (2^sh steps each), if the sign agreed with it
      auto rel = [&](u32 lo, u32 sh) -> usize {
                   return (usize)max<i32>(2+min<i32>(((i32)pa-(i32)(lo<<4))>>(sh+4), 2), 1)*(usize)(flip^1);
                 };
      u32 half = (u32)1<<(low-1);
      u32 d = a-base;
      usize mb = (cls*11+min<usize>(t, 14)-4)*5;
      usize mc = ((cls*11+min<usize>(t, 14)-4)*NEQ+nb)*5;
      usize r1 = rel(base, low-1);
      u32 top = imant.bit2(imant2, io, mb+r1, mc+r1, 2, (d>>(low-1))&1);
      if( low>1 ) {
        usize r2 = rel(base+(top<<(low-1)), low-2);
        u32 sec = imant.bit2(imant2, io, 110+mb+r2, IMANT2_2+mc+r2, 2, (d>>(low-2))&1);
        u32 r = low>2 ? io.raw(d&((half>>1)-1), low-2) : 0;
        m = base+((top<<(low-1))|(sec<<(low-2))|r);
      } else {
        m = base+(top<<(low-1));
      }
    } else {
      m = base;
    }
    i32 s = -(i32)(flip^(u32)pneg);
    return ((i32)m^s)-s;
  }

  #include "strong_SModel_rest.inc"

  #include "strong_SModel_edge.inc"

  #include "strong_SModel_block.inc"
};
