// strong: struct Pred, included by komla-jpeg.cpp inside namespace kj.

/// The interior value prediction of one component with its quantization table folded in.
struct Pred {
  /// q[v][u] times basis v (u) at the last sample, in 2^-12 (natural order)
  Arr<i32, 64> qc{};
  /// q[v][u] times the gradient of basis v (u) at the last sample, in 2^-12
  Arr<i32, 64> gc{};
  Arr<i32, 64> gr{};
  Arr<i32, 64> qr{};
  /// dequantization factors
  Arr<i32, 64> q{};
  /// q[v][u] times basis v (u) at the first sample, and its gradient there, in 2^-12, none for
  /// v = 0 (u = 0): the weights of a block's own coefficients in the edge extrapolation
  Arr<i32, 64> qc0{};
  Arr<i32, 64> gc0{};
  Arr<i32, 64> qr0{};
  Arr<i32, 64> gr0{};
  /// per interior position, the weights of its inputs (in the order of NLSW) in units of
  /// 2^-16 of 1/16 quantization step of the predicted coefficient per dequantized unit
  Arr<Arr<i32, NLSW>, 49> w{};
  /// steps of the sign-sign adaptation of `w` to the image (a fraction of the learned weights)
  Arr<i32, 49> mu{};

  static Pred new_(Slice<i16> lsw, usize cls, const Arr<u16, 64>& q) {
    Pred p{};
    for( usize k = 0; k<64; k++ ) {
      i64 x = (i64)q[k];
      p.qc[k] = (i32)(x*COS7[k/8]);
      p.qr[k] = (i32)(x*COS7[k%8]);
      p.gc[k] = (i32)(x*(COS7[k/8]-COS6[k/8]));
      p.gr[k] = (i32)(x*(COS7[k%8]-COS6[k%8]));
      p.q[k] = (i32)x;
      usize v = k/8, u = k%8;
      if( v>0 ) {
        p.qc0[k] = (i32)(x*COS0[v]);
        p.gc0[k] = (i32)(x*(COS0[v]-COS1[v]));
      }
      if( u>0 ) {
        p.qr0[k] = (i32)(x*COS0[u]);
        p.gr0[k] = (i32)(x*(COS0[u]-COS1[u]));
      }
    }
    for( usize j = 0; j<49; j++ ) {
      i64 qt = (i64)max<u16>(q[(usize)INTERIOR[j]], 1);
      for( usize k = 0; k<NLSW; k++ ) {
        i64 n = (i64)lsw[(cls*49+j)*NLSW+k]<<8;
        p.w[j][k] = (i32)s_div_euclid64(n+qt/2, qt);
      }
      u32 m = 0;
      for( i32 w : p.w[j] ) {
        m += uabs32(w);
      }
      m /= (u32)NLSW;
      p.mu[j] = (i32)max<u32>(m>>MU_SHIFT, 1);
    }
    return p;
  }
};
