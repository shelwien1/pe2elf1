// mod: analyze_image(), included by komla-jpeg.cpp inside namespace kj.

// `analyze` without the trailer: fills `p` (its header ends with the coded header blob) and
// returns the coded side info, which goes after the trailer, and the position of the trailer.
// (C++ only: a function of its own, and never inlined, so that its locals are not on the stack
// while `encode_trailer` recurses into the next JPEG of a concatenated file; the `Layout` alone
// is about 0.9 kB here, with its components inline. The stripes need the frame, so they are cut
// here, before the trailer is coded and not after it; nothing here depends on the trailer.)
KJ_NOINLINE Pair<Vec<u8>, usize> analyze_image(Slice<u8> data, Prepared& p) {
  Layout l = parse(data, true);
  auto [coefs, sides] = decode_scans(l, data);
  // regenerate every scan from the coefficients; this also codes the side info
  Encoder side_enc = Encoder::new_();
  Arr<Arr<u32, 2>, 8> counts{};
  for( usize i = 0; i<l.scans.size()&&i<sides.size(); i++ ) {
    const Scan& s = l.scans[i];
    const ScanSide& rec = sides[i];
    auto sc = SideCoder<Encoder>::new_(side_enc, &rec, counts);
    Vec<u8> regen = m_encode_scan(l.frame, s, coefs, sc);
    usize seg0 = get<0>(s.seg), seg1 = get<1>(s.seg);
    if( !mod_eq(regen, data.subspan(seg0, seg1-seg0)) ) {
      fail("scan data cannot be reproduced exactly from its coefficients");
    }
  }
  Vec<u8> side = side_enc.finish();
  const Frame& f = l.frame;
  Vec<u8> h;
  h.reserve(4096);
  mod_put_magic(h);
  h.push_back(KIND);
  h.push_back(VERSION);
  h.push_back(MODE_JPEG);
  put_varint(h, (u64)data.size());
  mod_put_le32(h, crc32(data));
  {
    Vec<u8> c = encode(l.blob);
    put_varint(h, (u64)l.blob.size());
    put_varint(h, (u64)c.size());
    mod_extend(h, c);
  }
  Vec<Pair<usize, usize> > rows = stripe_rows(f);
  Vec<Vec<i16> > stripes;
  for( const auto& r : rows ) stripes.push_back(stripe_coefs(f, coefs, r.first, r.second));
  JpegInfo info = jpeg_info(f, rows.size(), MODE_JPEG);
  p.header = move(h);
  p.blob = move(l.blob);
  p.stripes = move(stripes);
  p.info = move(info);
  return {move(side), l.end};
}
