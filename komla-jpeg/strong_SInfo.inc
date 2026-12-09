// strong: struct SInfo, included by komla-jpeg.cpp inside namespace kj.

/// What a block's right and lower neighbours use: its nonzero counts.
struct SInfo {
  u8 nz77 = 0;
  u8 nzr = 0;
  u8 nzc = 0;
  /// token of the DC prediction error
  u8 dct = 0;
  /// signs that agreed minus signs that disagreed with the other components (see `Cross`)
  i8 agree = 0;
  i8 agree2 = 0;
  /// sum of the AC magnitudes (each capped at 4095) if there was a `Cross`
  u32 asum = 0;
  /// decaying memory of how far the left (above) DC extrapolation was off here, in 1/16 steps
  u16 dcl = 0;
  u16 dca = 0;
  /// octave of the summed interior magnitudes (0 if AC was not coded), and of all AC magnitudes
  /// (if DC was coded)
  u8 ea = 0;
  u8 eac = 0;
};
