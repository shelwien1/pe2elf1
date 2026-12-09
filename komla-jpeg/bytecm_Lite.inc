// bytecm: struct Lite, included by komla-jpeg.cpp inside namespace kj.

// The light model: fewer orders in smaller tables (they stay in cache), one mixer selected by
// the match length and the bit position, one APM on the bits of the byte so far.
struct Lite {
  const Tables* t = nullptr;
  Arr<CtxTable, NLITE> tabs;
  Arr<u32, NLITE> hashes{};
  Mixer mix;
  Apm apm;
  Arr<i32, NLITE+2> x{};
  Vec<u8> hist;
  Match m;

  static Lite new_(usize n) {
    const Tables& t = tables();
    u32 cap = clamp<u32>((u32)64-lz64((u64)max<usize>(n, 1))+1, 10, 13);
    Arr<CtxTable, NLITE> tabs;
    for( usize k = 0; k<NLITE; k++ ) {
      tabs[k] = CtxTable::new_(LITE_ORDERS[k]==0 ? 5 : cap, 4, 255);
    }
    Vec<u8> hist;
    hist.reserve(n);
    return Lite{
      &t,
      tabs,
      Arr<u32, NLITE>{},
      Mixer::new_(NLITE+2, 17*8, 500, 1<<14),
      Apm::new_(256, 6, t),
      Arr<i32, NLITE+2>{},
      move(hist),
      Match::new_(cap-2),
    };
  }

  #include "bytecm_Lite_code_byte.inc"
};
