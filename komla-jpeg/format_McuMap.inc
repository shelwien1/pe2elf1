// format: struct McuMap, included by komla-jpeg.cpp inside namespace kj.

/// Block coordinates (component, x, y) of every block coded in each MCU of a scan.
struct McuMap {
  usize count = 0;
  bool interleaved = false;
  usize mcux = 0;
  ArrVec<Tuple<usize, usize, usize>, MCU_BLOCKS> units;

  static McuMap new_(const Frame& f, const Scan& s) {
    if( s.interleaved() ) {
      ArrVec<Tuple<usize, usize, usize>, MCU_BLOCKS> units;
      for( usize j = 0; j<s.comps.size(); j++ ) {
        const Comp& c = f.comps[s.comps[j]];
        for( usize v = 0; v<c.v; v++ ) {
          for( usize h = 0; h<c.h; h++ ) {
            units.push_back(Tuple<usize, usize, usize>{j, h, v});
          }
        }
      }
      return McuMap{f.mcux* f.mcuy, true, f.mcux, move(units)};
    } else {
      const Comp& c = f.comps[s.comps[0]];
      ArrVec<Tuple<usize, usize, usize>, MCU_BLOCKS> units;
      units.push_back(Tuple<usize, usize, usize>{0, 0, 0});
      return McuMap{c.bw* c.bh, false, c.bw, move(units)};
    }
  }

  /// Calls `f(scan component index, block x, block y)` for every block of MCU `m`.
  template <class F>
  inline void blocks(const Frame& f, const Scan& s, usize m, F&& cb) const {
    usize mx = m%mcux;
    usize my = m/mcux;
    if( !interleaved ) {
      cb((usize)0, mx, my);
      return;
    }
    for( const auto& [j, h, v] : units ) {
      const Comp& c = f.comps[s.comps[j]];
      cb(j, mx*c.h+h, my*c.v+v);
    }
  }
};
