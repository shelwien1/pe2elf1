// mod: verify_scans(), included by komla-jpeg.cpp inside namespace kj.

// Regenerates every scan from the stripes `next` yields (in order) and checks that the bytes
// match the input, recording the side info that reproduces them; hands each checked stripe to
// `pass`. Returns the side info of all scans.
Vec<u8> verify_scans(const Layout& l, Slice<u8> data, Slice<Pair<usize, usize> > rows,
                     const FnRef<Option<Stripe>()>& next, const FnRef<void(Stripe)>& pass) {
  const Frame& f = l.frame;
  usize n = l.scans.size();
  auto mismatch = []() -> String {
                    return "scan data cannot be reproduced exactly from its coefficients";
                  };
  Vec<Choices> chs;
  chs.reserve(n);
  for( usize i = 0; i<n; i++ ) chs.push_back(Choices::record());
  Vec<Vec<u8> > outs(n);
  Vec<usize> done(n, 0);
  Vec<Vec<SeqState> > cps(n);
  auto check = [&](usize i, Slice<u8> b, SliceMut<usize> done) {
                 const Scan& s = l.scans[i];
                 usize seg0 = get<0>(s.seg), seg1 = get<1>(s.seg);
                 Slice<u8> seg = data.subspan(seg0, seg1-seg0);
                 // data[s.seg.0..s.seg.1].get(done[i]..done[i] + b.len()) != Some(b)
                 if( done[i]+b.size()>seg.size()||!equal(b.begin(), b.end(), seg.begin()+done[i]) ) {
                   fail(mismatch());
                 }
                 done[i] += b.size();
               };
  {
    Vec<ScanEnc> encs = ScanEnc::all(l, chs, outs);
    while( true ) {
      Option<Stripe> nx = next();
      if( !nx ) break;
      Stripe& st = *nx;
      usize my0 = rows[st.k].first, my1 = rows[st.k].second;
      for( usize i = 0; i<encs.size()&&i<l.scans.size(); i++ ) {
        ScanEnc& e = encs[i];
        const Scan& s = l.scans[i];
        e.choices().feed(st.sides[i]);
        const Vec<Vec<i16> >& bufs = st.bufs;
        e.rows(f, s, my0, my1, [&](usize ci, usize bx, usize by) -> const Arr<i16, 64>& {
          const Comp& c = f.comps[ci];
          return *reinterpret_cast<const Arr<i16, 64>*>(bufs[ci].data()+((by-my0*c.v)*c.pw+bx)*64);
        });
        Vec<u8>& b = e.bytes();
        check(i, b, done);
        b.clear();
        if( e.Seq ) {
          if( st.k+1<rows.size() ) {
            cps[i].push_back(e.Seq->state((u64)done[i]));
          }
        }
      }
      pass(move(st));
    }
    for( usize i = 0; i<encs.size()&&i<l.scans.size(); i++ ) {
      ScanEnc& e = encs[i];
      const Scan& s = l.scans[i];
      if( e.Prog ) {
        Vec<u8> rest = e.Prog->finish(s);
        check(i, rest, done);
      } else {
        e.Seq->finish();
      }
    }
  }
  Vec<u8> side;
  for( usize i = 0; i<chs.size()&&i<l.scans.size(); i++ ) {
    const Scan& s = l.scans[i];
    check(i, outs[i], done);
    usize seg0 = get<0>(s.seg), seg1 = get<1>(s.seg);
    if( done[i]!=seg1-seg0 ) {
      fail(mismatch());
    }
    put_side(side, chs[i].into_side(), seg1-seg0, cps[i], s.comps.size());
  }
  return side;
}
