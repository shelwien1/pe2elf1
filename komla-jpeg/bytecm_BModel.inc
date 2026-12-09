// bytecm: struct BModel, included by komla-jpeg.cpp inside namespace kj.

struct BModel {
  const Tables* t = nullptr;
  Arr<CtxTable, NORD> tabs;
  Arr<u32, NORD> hashes{};
  Mixer mix;
  Mixer mix2;
  Mixer mf;
  Apm apm;
  Apm apm2;
  Arr<i32, B_NIN> x{};
  Vec<u8> hist;
  Match m;
  u32 word = 0;

  static BModel new_(usize n) {
    const Tables& t = tables();
    u32 cap = clamp<u32>((u32)64-lz64((u64)max<usize>(n, 1))+1, 10, 17);
    Arr<CtxTable, NORD> tabs;
    for( usize i = 0; i<NORD; i++ ) {
      tabs[i] = CtxTable::new_(i==0 ? 8 : cap, 4, 255);
    }
    Vec<u8> hist;
    hist.reserve(n);
    return BModel{
      &t,
      tabs,
      Arr<u32, NORD>{},
      Mixer::new_(B_NIN, 256, 500, 1<<14),
      Mixer::new_(B_NIN, 17*8, 500, 1<<14),
      Mixer::new_(3, 1, 300, 1<<15),
      Apm::new_(256*256, 6, t),
      Apm::new_(1<<16, 6, t),
      Arr<i32, B_NIN>{},
      move(hist),
      Match::new_(min<u32>(cap-2, 20)),
      0,
    };
  }

  void start_byte() {
    const Vec<u8>& h = this->hist;
    usize n = h.size();
    auto b = [&](usize i) -> u32 {
               return n>=i ? (u32)h[n-i] : 0;
             };
    this->hashes[0] = 0;
    u32 v = 0;
    for( usize ord = 1; ord<=6; ord++ ) {
      v = hash2(v+(u32)ord, b(ord));
      this->hashes[ord] = hash2(v, (u32)ord*0x9E37);
    }
    this->hashes[7] = hash2(this->word, 0x77);
    this->m.next(h);
  }

  void set_nibble(u32 nib) {
    for( usize i = 0; i<NORD; i++ ) {
      u32 h = i==0 ? nib : hash2(this->hashes[i], nib);
      this->tabs[i].set(h);
    }
  }

  #include "bytecm_BModel_code_byte.inc"
};
