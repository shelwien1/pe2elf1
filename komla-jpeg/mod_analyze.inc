// mod: analyze(), included by komla-jpeg.cpp inside namespace kj.

Prepared analyze(Slice<u8> data) {
  if( data.size()>(usize)Lim<u32>::max() ) {
    fail("file too large");
  }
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
  Slice<u8> trailer = data.subspan(l.end);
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
  {
    auto [kind, c] = encode_trailer(trailer);
    put_varint(h, (u64)trailer.size());
    put_varint(h, (u64)c.size());
    h.push_back(kind);
    mod_extend(h, c);
  }
  put_varint(h, (u64)side.size());
  mod_extend(h, side);
  Vec<Pair<usize, usize> > rows = stripe_rows(f);
  Vec<Vec<i16> > stripes;
  for( const auto& r : rows ) stripes.push_back(stripe_coefs(f, coefs, r.first, r.second));
  JpegInfo info = jpeg_info(f, rows.size(), MODE_JPEG);
  Prepared p;
  p.header = move(h);
  p.blob = move(l.blob);
  p.stripes = move(stripes);
  p.info = move(info);
  return p;
}
