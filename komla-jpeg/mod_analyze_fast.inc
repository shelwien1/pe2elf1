// mod: analyze_fast(), included by komla-jpeg.cpp inside namespace kj.

Pair<Vec<u8>, JpegInfo> analyze_fast(Slice<u8> data, u32 depth, u8 mode) {
  if( data.size()>(usize)Lim<u32>::max() ) {
    fail("file too large");
  }
  Layout l = parse(data, true);
  const Frame& f = l.frame;
  Vec<Pair<usize, usize> > rows = fast_stripes(f, mode);
  StripeGeom geom = StripeGeom::new_(l);
  Slice<u8> trailer = data.subspan(l.end);
  // the header bytes and the trailer (which may be another JPEG)
  auto extras = [&]() -> Pair<Vec<u8>, Pair<u8, Vec<u8> > > {
                  Vec<u8> blob = encode_blob(l.blob, depth, mode);
                  Pair<u8, Vec<u8> > t;
                  bool nested_ok = false;
                  if( is_jpeg(trailer)&&depth<MAX_DEPTH ) {
                    auto [nested, info] = compress_nested(trailer, depth+1, mode);
                    if( info.mode==mode&&nested.size()<trailer.size() ) {
                      t = {TRAILER_FAST, move(nested)};
                      nested_ok = true;
                    }
                  }
                  if( !nested_ok ) {
                    t = {TRAILER_CM, encode_bytes(trailer)};
                  }
                  return {move(blob), move(t)};
                };
  Vec<ScanDec> decs;
  decs.reserve(l.scans.size());
  for( const Scan& s : l.scans ) {
    usize seg0 = get<0>(s.seg), seg1 = get<1>(s.seg);
    decs.push_back(ScanDec::new_(f, s, data.subspan(seg0, seg1-seg0)));
  }
  // the coefficients of stripe k, from every scan
  auto decode = [&](usize k) -> Stripe {
                  usize my0 = rows[k].first, my1 = rows[k].second;
                  Vec<Vec<i16> > bufs;
                  for( const Comp& c : f.comps ) bufs.push_back(Vec<i16>((my1-my0)*c.v*c.pw*64, 0));
                  Vec<SliceMut<i16> > planes;
                  for( Vec<i16>& b : bufs ) planes.push_back(SliceMut<i16>(b));
                  for( usize i = 0; i<decs.size()&&i<l.scans.size(); i++ ) {
                    ScanDec& d = decs[i];
                    const Scan& s = l.scans[i];
                    d.rows(f, s, my0, my1, my0, planes);
                    if( my1==f.mcuy ) {
                      d.finish();
                    }
                  }
                  Vec<ScanSide> sides;
                  for( ScanDec& d : decs ) sides.push_back(exchange(d.side, ScanSide{}));
                  Stripe st;
                  st.k = k;
                  st.bufs = move(bufs);
                  st.sides = move(sides);
                  return st;
                };
  auto encode = [&](Stripe& st) {
                  Vec<SliceMut<i16> > planes;
                  for( Vec<i16>& b : st.bufs ) planes.push_back(SliceMut<i16>(b));
                  return geom.encode(mode, rows[st.k], planes);
                };
  Vec<Option<Pair<Vec<u8>, Vec<u8> > > > streams(rows.size());
  Vec<u8> side;
  Pair<Vec<u8>, Pair<u8, Vec<u8> > > ex;
  {
    usize k = 0;
    auto next = [&]() -> Option<Stripe> {
                  if( k==rows.size() ) {
                    return None;
                  }
                  k += 1;
                  return decode(k-1);
                };
    side = verify_scans(l, data, rows, next, [&](Stripe st) {
      streams[st.k] = encode(st);
    });
    ex = extras();
  }
  Vec<u8>& blob = ex.first;
  u8 kind = ex.second.first;
  Vec<u8>& tc = ex.second.second;
  // streams.into_iter().collect::<Option<_>>().ok_or(...)
  Vec<Pair<Vec<u8>, Vec<u8> > > streams_;
  for( auto& s : streams ) {
    if( !s ) fail("coefficients out of the range Komla can code");
    streams_.push_back(move(*s));
  }
  usize cap = 4096+blob.size()+tc.size()+side.size();
  for( const auto& s : streams_ ) cap += s.first.size()+s.second.size();
  Vec<u8> h;
  h.reserve(cap);
  mod_put_magic(h);
  h.push_back(KIND);
  h.push_back(fast_version());
  h.push_back(mode);
  put_varint(h, (u64)data.size());
  mod_put_le32(h, crc32(data));
  put_varint(h, (u64)l.blob.size());
  put_varint(h, (u64)blob.size());
  mod_extend(h, blob);
  put_varint(h, (u64)trailer.size());
  h.push_back(kind);
  put_varint(h, (u64)tc.size());
  mod_extend(h, tc);
  put_varint(h, (u64)side.size());
  mod_extend(h, side);
  put_varint(h, (u64)streams_.size());
  for( const auto& [r, w] : streams_ ) {
    put_varint(h, (u64)r.size());
    put_varint(h, (u64)w.size());
  }
  for( const auto& [r, w] : streams_ ) {
    mod_extend(h, r);
    mod_extend(h, w);
  }
  JpegInfo info = jpeg_info(f, rows.size(), mode);
  return {move(h), move(info)};
}
