// format: struct ScanDec, included by komla-jpeg.cpp inside namespace kj.

/// Incremental decoder of one scan, fed frame MCU rows in order, so all scans of a file can be
/// decoded stripe by stripe.
struct ScanDec {
  BitReader r;
  McuMap map;
  Arr<i32, 4> pred{};
  u32 eobrun = 0;
  usize rst = 0;
  /// MCUs (interleaved scan) or blocks decoded so far
  usize m = 0;
  /// the choices found so far (the caller may take them between calls)
  ScanSide side;

  static ScanDec new_(const Frame& f, const Scan& s, Slice<u8> seg) {
    ScanDec d;
    d.r = BitReader::new_(seg);
    d.map = McuMap::new_(f, s);
    d.pred = Arr<i32, 4>{0, 0, 0, 0};
    d.eobrun = 0;
    d.rst = 0;
    d.m = 0;
    d.side = ScanSide{};
    return d;
  }

  #include "format_ScanDec_rows.inc"

  /// Ends the scan after its last rows: the final padding and the bytes after it.
  void finish() {
    if( m!=map.count ) {
      fail("scan rows missing");
    }
    if( eobrun>0 ) {
      fail("end-of-band run past the end of the scan");
    }
    auto [pad, ones] = r.align();
    side.pads.push_back(pad);
    side.pads_not_ones |= !ones;
    Slice<u8> rest = r.seg.subspan(r.pos);
    side.garbage = Vec<u8>(rest.begin(), rest.end());
  }
};
