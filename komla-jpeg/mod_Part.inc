// mod: struct Part, included by komla-jpeg.cpp inside namespace kj.

// One part of the restored file (a stretch of header bytes, a scan or the trailer), written
// in order and checksummed on the way.
struct Part {
  u64 start = 0;
  u64 at = 0;
  u64 end = 0;
  u32 crc = 0;
  // bytes not yet passed to the sink (they end at `at`); whole chunks write faster
  Vec<u8> buf;

  static Part new_(u64 start, u64 len) {
    Part p;
    p.start = start;
    p.at = start;
    p.end = start+len;
    p.crc = 0;
    return p;
  }

  void write(Sink& sink, Slice<u8> data) {
    if( at+(u64)data.size()>end ) {
      fail("checksum mismatch: the .komla file is damaged or incomplete");
    }
    crc = crc32_continue(crc, data);
    at += (u64)data.size();
    if( buf.empty()&&data.size()>=PART_CHUNK ) {
      sink.put(at-(u64)data.size(), data);
      return;
    }
    mod_extend(buf, data);
    if( buf.size()>=PART_CHUNK ) {
      flush(sink);
    }
  }

  void flush(Sink& sink) {
    if( !buf.empty() ) {
      sink.put(at-(u64)buf.size(), buf);
      buf.clear();
    }
  }
};
