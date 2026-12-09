// fast: struct FModel, included by komla-jpeg.cpp inside namespace kj.

/// Adaptive distributions of one stripe.
struct FModel {
  FTable nz_hi;
  FTable nz_lo;
  FCountedBits zero;
  FTable mag;
  FTable nze;
  FCountedBits ezero;
  FTable emag;
  FBits esign;
  FTable esc;
  FTable dc;
  FBits emant;

  /// A model with the learned initial distributions (flat ones while training).
  static FModel new_() {
    return FModel::build();
  }

  #include "fast_FModel_build.inc"

  #include "fast_FModel_rest.inc"

  #include "fast_FModel_edge.inc"

  #include "fast_FModel_block.inc"
};
