// format: parse(), included by komla-jpeg.cpp inside namespace kj.

/// Parses the marker structure. `with_entropy`: the input is a JPEG file (scan data follows each
/// SOS); otherwise it is a header blob in which each SOS is directly followed by the next marker.
Layout parse(Slice<u8> b, bool with_entropy) {
  if( b.size()<4||b[0]!=0xFF||b[1]!=0xD8 ) {
    fail("not a JPEG file");
  }
  usize pos = 2;
  Vec<u8> blob;
  blob.reserve(4096);
  usize copied = 0;
  Option<Frame> frame = None;
  Arr<Option<Arr<u16, 64> >, 4> qt{};
  Arr<Arr<Option<Huff>, 4>, 2> dht{};
  usize ri = 0;
  Vec<Scan> scans;
  for(;; ) {
    while( pos<b.size()&&b[pos]!=0xFF ) {
      pos += 1;
    }
    while( pos<b.size()&&b[pos]==0xFF ) {
      pos += 1;
    }
    if( pos>=b.size() ) {
      fail("missing EOI marker");
    }
    u8 m = b[pos];
    pos += 1;
    if( m==0xD9 ) {
      break;
    } else if( m==0xD8||(m>=0xD0&&m<=0xD7)||m==0x01||m==0x00 ) {
      char buf[64];
      snprintf(buf, sizeof buf, "unexpected marker FF%02X", (unsigned)m);
      fail(buf);
    }
    if( pos+2>b.size() ) {
      fail("truncated segment");
    }
    usize len = be16(b, pos);
    if( len<2||pos+len>b.size() ) {
      fail("truncated segment");
    }
    Slice<u8> seg = b.subspan(pos+2, len-2);
    pos += len;
    if( m==0xC0||m==0xC1||m==0xC2 ) {
      if( frame.has_value() ) {
        fail("more than one frame");
      }
      frame = parse_sof(seg, m==0xC2);
    } else if( m==0xC3||(m>=0xC5&&m<=0xC7)||(m>=0xC9&&m<=0xCB)||(m>=0xCD&&m<=0xCF) ) {
      fail("unsupported JPEG process (lossless, hierarchical or arithmetic coding)");
    } else if( m==0xC4 ) {
      usize i = 0;
      while( i<seg.size() ) {
        usize tc = (usize)(seg[i]>>4);
        usize th = (usize)(seg[i]&15);
        if( tc>1||th>3||i+17>seg.size() ) {
          fail("bad DHT");
        }
        Arr<u8, 17> counts{};
        copy(seg.begin()+(isize)(i+1), seg.begin()+(isize)(i+17), counts.begin()+1);
        usize n = 0;
        for( u8 c : counts ) {
          n += (usize)c;
        }
        if( n>256||i+17+n>seg.size() ) {
          fail("bad DHT");
        }
        Slice<u8> sy = seg.subspan(i+17, n);
        dht[tc][th] = Huff::new_(counts, sy);
        i += 17+n;
      }
    } else if( m==0xDB ) {
      usize i = 0;
      while( i<seg.size() ) {
        u8 pq = (u8)(seg[i]>>4);
        usize tq = (usize)(seg[i]&15);
        usize n = pq==0 ? 64 : 128;
        if( pq>1||tq>3||i+1+n>seg.size() ) {
          fail("bad DQT");
        }
        Arr<u16, 64> t{};
        for( usize k = 0; k<64; k++ ) {
          u16 v = pq==0 ? (u16)seg[i+1+k] : (u16)be16(seg, i+1+2*k);
          t[NATURAL[k]] = max<u16>(v, 1);
        }
        qt[tq] = t;
        i += 1+n;
      }
    } else if( m==0xDD ) {
      if( seg.size()!=2 ) {
        fail("bad DRI");
      }
      ri = be16(seg, 0);
    } else if( m==0xDC ) {
      fail("DNL marker not supported");
    } else if( m==0xDA ) {
      if( !frame.has_value() ) {
        fail("scan before frame header");
      }
      Frame& f = *frame;
      Scan sc = parse_sos(seg, f, dht, ri);
      for( usize ci : sc.comps ) {
        Comp& c = f.comps[ci];
        if( c.q[0]==0 ) {
          if( !qt[c.tq].has_value() ) {
            fail("missing quantization table");
          }
          c.q = *qt[c.tq];
        }
      }
      blob.insert(blob.end(), b.begin()+(isize)copied, b.begin()+(isize)pos);
      sc.blob_pos = blob.size();
      usize start = pos;
      if( with_entropy ) {
        while( pos+1<b.size() ) {
          if( b[pos]==0xFF ) {
            u8 n = b[pos+1];
            if( n==0x00||(n>=0xD0&&n<=0xD7) ) {
              pos += 2;
              continue;
            }
            break;
          }
          pos += 1;
        }
        if( pos+1>=b.size() ) {
          fail("scan data runs to the end of the file");
        }
      }
      sc.seg = {start, pos};
      copied = pos;
      scans.push_back(move(sc));
    }
  }
  blob.insert(blob.end(), b.begin()+(isize)copied, b.begin()+(isize)pos);
  if( !frame.has_value() ) {
    fail("no frame header");
  }
  if( scans.empty() ) {
    fail("no scans");
  }
  for( const Comp& c : frame->comps ) {
    if( c.q[0]==0 ) {
      bool used = false;
      for( const Scan& s : scans ) {
        for( usize ci : s.comps ) {
          if( frame->comps[ci].id==c.id ) {
            used = true;
            break;
          }
        }
        if( used ) {
          break;
        }
      }
      if( used ) {
        fail("missing quantization table");
      }
    }
  }
  Layout l;
  l.frame = move(*frame);
  l.scans = move(scans);
  l.blob = move(blob);
  l.end = pos;
  return l;
}
