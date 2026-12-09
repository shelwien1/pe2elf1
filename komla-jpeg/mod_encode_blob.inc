// mod: encode_blob(), included by komla-jpeg.cpp inside namespace kj.

// Codes a header blob: JPEG pictures embedded in it (thumbnails in Exif or Photoshop
// segments, often the same one twice) in `mode` where that is smaller, the rest with the
// light context-mixing model, or the byte model where that is not larger. Without pictures
// and with the byte model this is `encode_bytes`; otherwise
//   BLOB_PICTURES or BLOB_LITE | varint count | per picture: varint bytes of the rest before
//   it, varint length, varint coded length, coded picture (length 0: varint index of an
//   earlier picture with the same bytes) | rest (`encode_bytes` or
//   `encode_lite`)
Vec<u8> encode_blob(Slice<u8> blob, u32 depth, u8 mode) {
  // (gap, start, length, coded or earlier index): Result<Vec<u8>, usize>
  Vec<Tuple<usize, usize, usize, Result<Vec<u8>, usize> > > pics;
  Vec<u8> rest;
  // (the blob itself starts with a start-of-image marker; every candidate may be parsed up to
  // the end of the blob, so there are only a few)
  usize from = 0, i = 1;
  u32 iters = depth<MAX_DEPTH ? 16 : 0;
  for( u32 it = 0; it<iters; it++ ) {
    // blob[i..].windows(3).position(|w| w == [0xFF, 0xD8, 0xFF])
    Slice<u8> w = blob.subspan(i);
    Option<usize> kk;
    for( usize q = 0; q+3<=w.size(); q++ ) {
      if( w[q]==0xFF&&w[q+1]==0xD8&&w[q+2]==0xFF ) {
        kk = q;
        break;
      }
    }
    if( !kk ) break;
    usize s = i+*kk;
    i = s+1;
    // let Ok(l) = parse(&blob[s..], true) else { continue };
    usize n = 0;
    if( !attempt([&] {
      n = parse(blob.subspan(s), true).end;
    }) ) {
      continue;
    }
    Slice<u8> pic = blob.subspan(s, n);
    // pics.iter().position(|p| &blob[p.1..p.1 + p.2] == pic)
    Option<usize> pj;
    for( usize j = 0; j<pics.size(); j++ ) {
      if( mod_eq(blob.subspan(get<1>(pics[j]), get<2>(pics[j])), pic) ) {
        pj = j;
        break;
      }
    }
    Result<Vec<u8>, usize> coded;
    if( pj ) {
      coded.err = *pj;
    } else {
      auto [c, info] = compress_nested(pic, depth+1, mode);
      if( info.mode==mode&&c.size()<n ) {
        coded.is_ok = true;
        coded.ok = move(c);
      } else {
        continue;
      }
    }
    mod_extend(rest, blob.subspan(from, s-from));
    pics.push_back({s-from, s, n, move(coded)});
    from = s+n;
    i = from;
  }
  mod_extend(rest, blob.subspan(from));
  Vec<u8> plain = encode_bytes(rest);
  Vec<u8> lite = encode_lite(rest);
  if( pics.empty()&&plain.size()<=lite.size() ) {
    return plain;
  }
  Vec<u8> out;
  out.push_back(plain.size()<=lite.size() ? BLOB_PICTURES : BLOB_LITE);
  put_varint(out, (u64)pics.size());
  for( const auto& [gap, _s, n, coded] : pics ) {
    put_varint(out, (u64)gap);
    put_varint(out, (u64)n);
    if( coded.is_ok ) {
      const Vec<u8>& c = coded.ok;
      put_varint(out, (u64)c.size());
      mod_extend(out, c);
    } else {
      usize j = coded.err;
      put_varint(out, 0);
      put_varint(out, (u64)j);
    }
  }
  if( plain.size()<=lite.size() ) {
    mod_extend(out, plain);
  } else {
    mod_extend(out, lite);
  }
  return out;
}
