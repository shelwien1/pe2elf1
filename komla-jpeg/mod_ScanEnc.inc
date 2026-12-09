// mod: struct ScanEnc, included by komla-jpeg.cpp inside namespace kj.

// (enum ScanEnc comes further down in the Rust file; verify_scans needs it)
// enum ScanEnc { Seq(SeqScan), Prog(ProgScan) }: exactly one of the two is set.
struct ScanEnc {
  Option<SeqScan> Seq;
  Option<ProgScan> Prog;

  /// An encoder for every scan of `l` with its choices `chs`, writing into `outs` (sequential
  /// scans; progressive ones have their own buffers). (C++: Rust repeats this where it is used)
  static Vec<ScanEnc> all(const Layout& l, Vec<Choices>& chs, Vec<Vec<u8> >& outs) {
    const Frame& f = l.frame;
    Vec<ScanEnc> encs;
    encs.reserve(l.scans.size());
    for( usize i = 0; i<l.scans.size()&&i<chs.size()&&i<outs.size(); i++ ) {
      const Scan& s = l.scans[i];
      Choices& ch = chs[i];
      Vec<u8>& out = outs[i];
      ScanEnc e;
      if( f.progressive ) {
        e.Prog.emplace(ProgScan::new_(s, f, ch, Vec<u8>{}));
      } else {
        e.Seq.emplace(SeqScan::new_(s, f, ch, out));
      }
      encs.push_back(move(e));
    }
    return encs;
  }

  template <class B>
  void rows(const Frame& f, const Scan& s, usize my0, usize my1, B&& blk) {
    if( Seq ) {
      Seq->rows(f, s, my0, my1, blk);
    } else {
      Prog->rows(f, s, my0, my1, my1==f.mcuy, blk);
    }
  }

  Vec<u8>& bytes() {
    if( Seq ) return Seq->bytes();
    return Prog->bytes();
  }

  Choices& choices() {
    if( Seq ) return Seq->choices();
    return Prog->choices();
  }
};
