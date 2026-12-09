// mod: restore(), included by komla-jpeg.cpp inside namespace kj.

// Restores the fast-mode or stored container in `inp` into `sink` at position `base`;
// returns the restored length and CRC-32 (already checked). Nothing is
// held in memory beyond a few stripes: scans are written straight to their place in the file.
Pair<u64, u32> restore(const Input& inp, u64 base, Sink& sink, u32 depth) {
  if( depth>MAX_DEPTH ) {
    fail("corrupt .komla file");
  }
  Rd r{&inp, 0};
  Vec<u8> head = r.bytes(min<u64>(7, inp.size()));
  if( head.size()<7||!is_container(head) ) {
    fail("not a Komla JPEG file");
  }
  if( head[5]!=fast_version() ) {
    fail("unsupported Komla JPEG version "+to_string((u32)head[5]));
  }
  u64 len = r.varint();
  u32 crc = mod_le32(r.bytes(4));
  if( head[6]==MODE_RAW&&inp.size()-r.pos==len ) {
    Part part = Part::new_(base, len);
    Vec<u8> buf(min<usize>((usize)len, (usize)1<<16), 0);
    while( part.at-base<len ) {
      usize n = (usize)min<u64>(len-(part.at-base), (u64)buf.size());
      inp.read_at(r.pos+(part.at-base), SliceMut<u8>(buf).subspan(0, n));
      part.write(sink, Slice<u8>(buf).subspan(0, n));
    }
    part.flush(sink);
    if( part.crc!=crc ) {
      fail(damaged());
    }
    return {len, crc};
  } else if( head[6]==MODE_RAW||head[6]==MODE_BYTES ) {
    Vec<u8> rest = r.bytes(inp.size()-r.pos);
    Vec<u8> out;
    if( head[6]==MODE_RAW ) {
      out = move(rest);
    } else {
      out = decode_bytes(rest, (usize)len);
    }
    if( (u64)out.size()!=len||crc32(out)!=crc ) {
      fail(damaged());
    }
    sink.put(base, out);
    return {len, crc};
  } else if( head[6]==MODE_FAST||head[6]==MODE_STRONG ) {
  } else {
    fail("not a fast-mode Komla JPEG file");
  }
  u8 mode = head[6];
  FastContainer c = parse_fast(inp, len, r.pos, depth);
  Layout l = parse(c.blob, false);
  const Frame& f = l.frame;
  Vec<Pair<usize, usize> > rows = fast_stripes(f, mode);
  if( rows.size()!=c.stripes.size() ) {
    fail("corrupt stripe table");
  }
  usize ncps = f.progressive ? 0 : rows.size()-1;
  Vec<Side> sides;
  sides.reserve(l.scans.size());
  Vec<u64> lens;
  lens.reserve(l.scans.size());
  {
    usize pos = 0;
    for( const Scan& s : l.scans ) {
      auto [side, n, cps_] = get_side(c.side, pos, (usize)len, ncps, s.comps.size());
      (void)cps_;
      sides.push_back(move(side));
      lens.push_back(n);
    }
  }
  // the parts in file order: the header bytes before each scan, the scan, the rest of the
  // header bytes, the trailer
  u64 at = base;
  Vec<Tuple<Part, usize, usize> > heads;
  heads.reserve(l.scans.size()+1);
  Vec<Part> scans;
  scans.reserve(l.scans.size());
  usize bpos = 0;
  for( usize i = 0; i<l.scans.size()&&i<lens.size(); i++ ) {
    const Scan& s = l.scans[i];
    u64 n = lens[i];
    heads.push_back({Part::new_(at, (u64)(s.blob_pos-bpos)), bpos, s.blob_pos});
    at += (u64)(s.blob_pos-bpos);
    bpos = s.blob_pos;
    scans.push_back(Part::new_(at, n));
    // at.checked_add(n).ok_or_else(damaged)
    u64 an = at+n;
    if( an<at ) fail(damaged());
    at = an;
  }
  heads.push_back({Part::new_(at, (u64)(c.blob.size()-bpos)), bpos, c.blob.size()});
  at += (u64)(c.blob.size()-bpos);
  Part trailer = Part::new_(at, get<3>(c.trailer));
  if( at+get<3>(c.trailer)-base!=len ) {
    fail(damaged());
  }
  for( auto& [p, a, b] : heads ) {
    p.write(sink, Slice<u8>(c.blob).subspan(a, b-a));
    p.flush(sink);
  }
  StripeGeom geom = StripeGeom::new_(l);
  auto read = [&](usize k, Vec<u8>& v) -> usize {
                auto [p, a, b] = c.stripes[k];
                v.resize((usize)(a+b), 0);
                inp.read_at(p, v);
                return (usize)a;
              };
  {
    Vec<Choices> chs;
    chs.reserve(sides.size());
    for( Side& sd : sides ) chs.push_back(Choices::replay(move(sd)));
    Vec<Vec<u8> > outs(l.scans.size());
    Vec<ScanEnc> encs = ScanEnc::all(l, chs, outs);
    // feeds frame MCU rows my0..my1 to every scan and writes out what they produce; the
    // blocks are in `planes`, `held[c]` block rows per component, from MCU row `top` on
    auto feed = [&](usize top, usize my0, usize my1, Slice<usize> held, Slice<SliceMut<i16> > planes, Sink& sink) {
                  for( usize i = 0; i<encs.size()&&i<l.scans.size()&&i<scans.size(); i++ ) {
                    ScanEnc& e = encs[i];
                    const Scan& s = l.scans[i];
                    Part& p = scans[i];
                    e.rows(f, s, my0, my1, [&](usize ci, usize bx, usize by) -> const Arr<i16, 64>& {
          const Comp& comp = f.comps[ci];
          usize slot = (by-top*comp.v)%held[ci];
          return *reinterpret_cast<const Arr<i16, 64>*>(planes[ci].data()+(slot*comp.pw+bx)*64);
        });
                    Vec<u8>& b = e.bytes();
                    p.write(sink, b);
                    b.clear();
                  }
                };
    {
      // one thread: decode each stripe into a ring of two MCU rows per component and turn
      // every MCU row back into scan data at once
      Vec<usize> held;
      for( usize vv : geom.v ) held.push_back(2*vv);
      Vec<Vec<i16> > ring;
      for( usize ci = 0; ci<f.comps.size()&&ci<held.size(); ci++ ) {
        ring.push_back(Vec<i16>(held[ci]*f.comps[ci].pw*64, 0));
      }
      Vec<u8> data;
      for( usize k = 0; k<rows.size(); k++ ) {
        usize my0 = rows[k].first, my1 = rows[k].second;
        if( k>0 ) {
          for( Vec<i16>& b : ring ) {
            fill(b.begin(), b.end(), (i16)0);
          }
        }
        usize split = read(k, data);
        Vec<Extent> ext = geom.extents(my0);
        Vec<SliceMut<i16> > planes;
        for( Vec<i16>& b : ring ) planes.push_back(SliceMut<i16>(b));
        Geometry g{};
        g.rows = held;
        g.width = geom.width;
        g.v = geom.v;
        g.ext = ext;
        g.q = geom.q;
        g.mcu_rows = my1-my0;
        Slice<u8> dd(data);
        decode_coefs(mode, dd.subspan(0, split), dd.subspan(split), planes, g,
                     [&](usize my, Slice<SliceMut<i16> > pl) {
          feed(my0, my0+my, my0+my+1, held, pl, sink);
        });
      }
    }
    for( usize i = 0; i<encs.size()&&i<l.scans.size()&&i<scans.size(); i++ ) {
      ScanEnc& e = encs[i];
      const Scan& s = l.scans[i];
      Part& p = scans[i];
      if( e.Prog ) {
        Vec<u8> rest = e.Prog->finish(s);
        p.write(sink, rest);
      } else if( e.Seq ) {
        e.Seq->finish();
      }
    }
    for( usize i = 0; i<outs.size()&&i<scans.size(); i++ ) {
      scans[i].write(sink, outs[i]);
      scans[i].flush(sink);
    }
  }
  auto [kind, tpos, cl, tl] = c.trailer;
  switch( kind ) {
  case TRAILER_CM: {
    Arr<u8, 1> first{0};
    inp.read_at(tpos, first);
    if( first[0]==0&&cl==tl+1 ) {
      // stored as it is (such as a video appended to the picture): copied piece by piece
      Vec<u8> buf(min<usize>((usize)tl, (usize)1<<16), 0);
      u64 at2 = 0;
      while( at2<tl ) {
        usize n = (usize)min<u64>(tl-at2, (u64)buf.size());
        inp.read_at(tpos+1+at2, SliceMut<u8>(buf).subspan(0, n));
        trailer.write(sink, Slice<u8>(buf).subspan(0, n));
        at2 += (u64)n;
      }
    } else {
      Vec<u8> coded((usize)cl, 0);
      inp.read_at(tpos, coded);
      Vec<u8> t = decode_bytes(coded, (usize)tl);
      Vec<u8>().swap(coded);            // drop(coded)
      trailer.write(sink, t);
    }
    trailer.flush(sink);
    break;
  }
  case TRAILER_FAST: {
    Sub sub(&inp, tpos, cl);
    auto [n, tcrc] = restore(sub, trailer.at, sink, depth+1);
    if( n!=tl ) {
      fail(damaged());
    }
    trailer.at += n;
    trailer.crc = tcrc;
    break;
  }
  default:
    fail("corrupt .komla file");
  }
  // the CRC of the whole file from the CRCs of its parts, in file order
  Vec<const Part*> order;
  order.reserve(2*scans.size()+2);
  for( usize i = 0; i<heads.size()&&i<scans.size(); i++ ) {
    order.push_back(&get<0>(heads[i]));
    order.push_back(&scans[i]);
  }
  order.push_back(&get<0>(heads[heads.size()-1]));
  order.push_back(&trailer);
  u32 total = 0;
  for( const Part* p : order ) {
    if( p->at!=p->end ) {
      fail(damaged());
    }
    total = crc32_combine(total, p->crc, p->end-p->start);
  }
  if( total!=crc ) {
    fail(damaged());
  }
  return {len, crc};
}
