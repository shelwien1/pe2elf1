// format: parse_sof(), included by komla-jpeg.cpp inside namespace kj.

Frame parse_sof(Slice<u8> s, bool progressive) {
  // usize::div_ceil
  auto div_ceil = [](usize a, usize d) -> usize {
                    usize q = a/d;
                    usize r = a%d;
                    return r>0 ? q+1 : q;
                  };
  if( s.size()<6 ) {
    fail("bad SOF");
  }
  if( s[0]!=8 ) {
    fail(to_string((unsigned)s[0])+"-bit JPEG not supported");
  }
  usize height = be16(s, 1);
  usize width = be16(s, 3);
  usize n = (usize)s[5];
  if( width==0||height==0 ) {
    fail("image size missing (DNL) or zero");
  }
  if( n==0||n>4||s.size()!=6+3*n ) {
    fail("bad SOF");
  }
  ArrVec<Comp, 4> comps;
  for( usize i = 0; i<n; i++ ) {
    u8 id = s[6+3*i];
    usize h = (usize)(s[7+3*i]>>4);
    usize v = (usize)(s[7+3*i]&15);
    usize tq = (usize)s[8+3*i];
    bool dup = false;
    for( const Comp& c : comps ) {
      if( c.id==id ) {
        dup = true;
        break;
      }
    }
    if( !(h>=1&&h<=4)||!(v>=1&&v<=4)||tq>3||dup ) {
      fail("bad SOF component");
    }
    Comp c;
    c.id = id;
    c.h = h;
    c.v = v;
    c.tq = tq;
    c.bw = 0;
    c.bh = 0;
    c.pw = 0;
    c.ph = 0;
    c.q.fill(0);
    comps.push_back(c);
  }
  usize hmax = comps[0].h;
  usize vmax = comps[0].v;
  for( const Comp& c : comps ) {
    hmax = max<usize>(hmax, c.h);
    vmax = max<usize>(vmax, c.v);
  }
  usize mcux = div_ceil(width, 8*hmax);
  usize mcuy = div_ceil(height, 8*vmax);
  usize total = 0;
  for( Comp& c : comps ) {
    c.bw = div_ceil(div_ceil(width*c.h, hmax), 8);
    c.bh = div_ceil(div_ceil(height*c.v, vmax), 8);
    c.pw = mcux*c.h;
    c.ph = mcuy*c.v;
    total += c.pw*c.ph;
  }
  if( total>MAX_BLOCKS ) {
    fail("image too large for recompression");
  }
  Frame fr;
  fr.progressive = progressive;
  fr.width = width;
  fr.height = height;
  fr.comps = move(comps);
  fr.mcux = mcux;
  fr.mcuy = mcuy;
  return fr;
}
