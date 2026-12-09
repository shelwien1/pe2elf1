// mod: rebuild_image(), included by komla-jpeg.cpp inside namespace kj.

// `rebuild` without the trailer. (C++ only: a function of its own, and never inlined, so that its
// locals are not on the stack while `decode_trailer` recurses into the next JPEG of a
// concatenated file; the `Layout` alone is about 0.9 kB here, with its components inline.)
KJ_NOINLINE Vec<u8> rebuild_image(const Container& c, Vec<Vec<i16> > stripes) {
  Layout l = parse(c.blob, false);
  const Frame& f = l.frame;
  Vec<Pair<usize, usize> > rows = stripe_rows(f);
  if( stripes.size()!=rows.size() ) {
    fail("corrupt stripe table");
  }
  Vec<Vec<i16> > coefs;
  for( const Comp& comp : f.comps ) {
    Vec<i16> v;
    v.reserve(comp.pw*comp.ph*64);
    coefs.push_back(move(v));
  }
  for( usize k = 0; k<stripes.size(); k++ ) {
    const Vec<i16>& s = stripes[k];
    usize my0 = rows[k].first, my1 = rows[k].second;
    usize off = 0;
    for( usize ci = 0; ci<f.comps.size(); ci++ ) {
      const Comp& comp = f.comps[ci];
      usize n = (my1-my0)*comp.v*comp.pw*64;
      // s.get(off..off + n)
      if( off+n>s.size() ) fail("stripe size mismatch");
      coefs[ci].insert(coefs[ci].end(), s.begin()+off, s.begin()+off+n);
      off += n;
    }
  }
  Vec<u8> out;
  out.reserve(c.len);
  Decoder dec = Decoder::new_(c.side);
  Arr<Arr<u32, 2>, 8> counts{};
  usize pos = 0;
  for( const Scan& s : l.scans ) {
    out.insert(out.end(), c.blob.begin()+pos, c.blob.begin()+s.blob_pos);
    pos = s.blob_pos;
    auto sc = SideCoder<Decoder>::new_(dec, nullptr, counts);
    sc.limit = c.len;
    Vec<u8> regen = m_encode_scan(f, s, coefs, sc);
    mod_extend(out, regen);
    if( out.size()>c.len ) {
      fail("checksum mismatch: the .komla file is damaged or incomplete");
    }
  }
  out.insert(out.end(), c.blob.begin()+pos, c.blob.end());
  return out;
}
