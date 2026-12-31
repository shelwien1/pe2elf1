// kjplanes.cpp -- komla-jpeg's coefficient planes of a JPEG file (its parse()
// and decode_scans()), for test/planes.sh, which compares them with the
// planes pjpg captures (a build with -DPJ_PLANES).
//
//   kjplanes IN.jpg OUT
//
// OUT, as pjpg's -DPJ_PLANES writes it for each image: the number of
// components, then per component its width and height in blocks and its
// blocks (64 coefficients each, natural order), all little-endian, the
// counts as u32 and the coefficients as i16.
//
// Build (test/planes.sh does): clang++ -std=c++17 -fwrapv -ffp-contract=off
//   -fno-exceptions -fno-rtti -nostdinc++ -O1 -o kjplanes test/kjplanes.cpp
//   -nostdlib++ -lm
#define KJ_NO_MAIN
#include "../../komla-jpeg/komla-jpeg.cpp"

static void put32(FILE* f, unsigned v) {
  for (int k = 0; k < 4; k++) fputc((int)(v >> 8 * k & 255), f);
}

int main(int argc, char** argv) {
  if (argc != 3) {
    fprintf(stderr, "usage: kjplanes IN.jpg OUT\n");
    return 2;
  }
  FILE* out = fopen(argv[2], "wb");
  if (!out) return 2;
  bool ok = kj::attempt([&] {
    kj::Vec<kj::u8> data = kj::cli_read(kj::String(argv[1]));
    kj::Slice<kj::u8> s(data);
    kj::Layout l = kj::parse(s, true);
    auto [coefs, sides] = kj::decode_scans(l, s);
    put32(out, (unsigned)l.frame.comps.size());
    for (kj::usize c = 0; c < l.frame.comps.size(); c++) {
      const kj::Comp& k = l.frame.comps[c];
      put32(out, (unsigned)k.pw), put32(out, (unsigned)k.ph);
      for (kj::usize i = 0; i < coefs[c].size(); i++) {
        unsigned v = (unsigned short)coefs[c][i];
        fputc((int)(v & 255), out), fputc((int)(v >> 8), out);
      }
    }
  });
  fclose(out);
  if (!ok) {
    fprintf(stderr, "kjplanes: %s: %s\n", argv[1], kj::error_msg().c_str());
    return 1;
  }
  return 0;
}
