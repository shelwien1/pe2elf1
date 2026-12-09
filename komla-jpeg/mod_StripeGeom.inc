// mod: struct StripeGeom, included by komla-jpeg.cpp inside namespace kj.

struct StripeGeom {
  Vec<usize> width;
  Vec<usize> v;
  Vec<Arr<u16, 64> > q;
  Vec<Tuple<bool, bool, Pair<usize, usize>, Pair<usize, usize> > > cov;

  static StripeGeom new_(const Layout& l) {
    const Frame& f = l.frame;
    StripeGeom g;
    for( const Comp& c : f.comps ) g.width.push_back(c.pw);
    for( const Comp& c : f.comps ) g.v.push_back(c.v);
    for( const Comp& c : f.comps ) g.q.push_back(c.q);
    g.cov = coverage(l);
    return g;
  }

  Vec<Extent> extents(usize my0) const {
    Vec<Extent> out;
    for( usize i = 0; i<cov.size()&&i<this->v.size(); i++ ) {
      const auto& c = cov[i];
      usize vv = this->v[i];
      usize r0 = my0*vv;
      Extent e{};
      e.dc = get<0>(c);
      e.ac = get<1>(c);
      e.dc_w = get<2>(c).first;
      e.dc_h = sat_sub<usize>(get<2>(c).second, r0);
      e.ac_w = get<3>(c).first;
      e.ac_h = sat_sub<usize>(get<3>(c).second, r0);
      out.push_back(e);
    }
    return out;
  }

  // Codes a stripe with the model of `mode`; returns (rANS bytes, raw bits), or `None` if
  // the coefficients cannot be represented (the file is then stored).
  Option<Pair<Vec<u8>, Vec<u8> > > encode(u8 mode, Pair<usize, usize> rows, SliceMut<SliceMut<i16> > planes) const {
    Vec<Extent> ext = extents(rows.first);
    Vec<usize> held;
    for( usize vv : this->v ) held.push_back(vv*(rows.second-rows.first));
    Geometry g{};
    g.rows = held;
    g.width = width;
    g.v = this->v;
    g.ext = ext;
    g.q = q;
    g.mcu_rows = rows.second-rows.first;
    if( mode==MODE_STRONG ) {
      return s_encode_stripe(planes, g);
    } else {
      return f_encode_stripe(planes, g);
    }
  }
};
