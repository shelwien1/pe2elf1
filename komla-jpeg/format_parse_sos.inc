// format: parse_sos(), included by komla-jpeg.cpp inside namespace kj.

Scan parse_sos(Slice<u8> s, const Frame& f, const Arr<Arr<Option<Huff>, 4>, 2>& dht, usize ri) {
  if( s.empty() ) {
    fail("bad SOS");
  }
  usize n = (usize)s[0];
  if( n==0||n>4||s.size()!=4+2*n ) {
    fail("bad SOS");
  }
  ArrVec<usize, 4> comps;
  ArrVec<usize, 4> td;
  ArrVec<usize, 4> ta;
  for( usize j = 0; j<n; j++ ) {
    u8 id = s[1+2*j];
    Option<usize> position = None;
    for( usize q = 0; q<f.comps.size(); q++ ) {
      if( f.comps[q].id==id ) {
        position = q;
        break;
      }
    }
    if( !position.has_value() ) {
      fail("scan refers to an unknown component");
    }
    usize ci = *position;
    if( find(comps.begin(), comps.end(), ci)!=comps.end() ) {
      fail("component twice in one scan");
    }
    comps.push_back(ci);
    td.push_back((usize)(s[2+2*j]>>4));
    ta.push_back((usize)(s[2+2*j]&15));
  }
  usize ss = (usize)s[1+2*n];
  usize se = (usize)s[2+2*n];
  u32 ah = (u32)(s[3+2*n]>>4);
  u32 al = (u32)(s[3+2*n]&15);
  if( f.progressive ) {
    bool ok = ss==0 ? se==0 : (n==1&&se>=ss&&se<=63);
    if( !ok||ah>13||al>13 ) {
      fail("invalid progressive scan");
    }
  } else {
    ss = 0;
    se = 63;
    ah = 0;
    al = 0;
  }
  if( n>1 ) {
    usize sum = 0;
    for( usize ci : comps ) {
      sum += f.comps[ci].h*f.comps[ci].v;
    }
    if( sum>MCU_BLOCKS ) {
      fail("too many blocks per MCU");
    }
  }
  bool need_dc = ss==0&&ah==0;
  bool need_ac = se>0;
  Vec<Option<Huff> > dc;
  dc.reserve(n);
  Vec<Option<Huff> > ac;
  ac.reserve(n);
  for( usize j = 0; j<n; j++ ) {
    if( need_dc ) {
      const Option<Huff>& t = dht[0][min<usize>(td[j], 3)];
      if( !t.has_value() ) {
        fail("missing Huffman table");
      }
      dc.push_back(*t);
    } else {
      dc.push_back(None);
    }
    if( need_ac ) {
      const Option<Huff>& t = dht[1][min<usize>(ta[j], 3)];
      if( !t.has_value() ) {
        fail("missing Huffman table");
      }
      ac.push_back(*t);
    } else {
      ac.push_back(None);
    }
    if( td[j]>3||ta[j]>3 ) {
      fail("bad Huffman table index");
    }
  }
  Scan sc;
  sc.comps = move(comps);
  sc.dc = move(dc);
  sc.ac = move(ac);
  sc.ss = ss;
  sc.se = se;
  sc.ah = ah;
  sc.al = al;
  sc.ri = ri;
  sc.blob_pos = 0;
  sc.seg = {0, 0};
  return sc;
}
