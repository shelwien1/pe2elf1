// strong: struct STable, included by komla-jpeg.cpp inside namespace kj.

/// Distributions with their update counts.
struct STable : CdfTable<SRate> {
  static STable new_(usize len, usize n, const SCdf& init) {
    return STable{{model_vec<SCdf>(len, init), model_vec<u8>(len, 0), n}};
  }

  /// Codes symbol `s` of `n` with the mean of distribution `i` and distribution `j` of `t2`
  /// (indices bounded by construction); both adapt to it.
  template <class I>
  KJ_INLINE usize sym2(STable& t2, I& io, usize i, usize j, usize n, usize s) {
    SCdf& c1 = cdf[i];
    u8& k1 = cnt[i];
    SCdf& c2 = t2.cdf[j];
    u8& k2 = t2.cnt[j];
    s = io.code(SCdf{I::L::mean2(c1._0, c2._0)}, s);
    KJ_ST(*this, i, s);
    KJ_ST(t2, j, s);
    c1.template update<typename I::L>(k1, s, n);
    c2.template update<typename I::L>(k2, s, n);
    return s;
  }

  /// As `sym2` with the mean of the two by the weight of group `g` of `w`, which adapts too.
  template <class I>
  KJ_INLINE usize sym2w(STable& t2, Walk& w, usize g, I& io, usize i, usize j, usize n, usize s) {
    SCdf& c1 = cdf[i];
    u8& k1 = cnt[i];
    SCdf& c2 = t2.cdf[j];
    u8& k2 = t2.cnt[j];
    Arr<Arr<u16, 16>, 2> md = I::L::mix(c1._0, c2._0, w.get(g));
    SCdf m{md[0]};
    const Arr<u16, 16>& d = md[1];
    s = io.code(m, s);
    KJ_ST(*this, i, s);
    KJ_ST(t2, j, s);
    w.learn(g, m, d, s, PAIR_SHIFT);
    c1.template update<typename I::L>(k1, s, n);
    c2.template update<typename I::L>(k2, s, n);
    return s;
  }

  /// The mean of distribution `i` and of the mean of distribution `j` of `t2` and `k` of `t3`
  /// by weight `w`, and the difference of the latter two (see `SLanes::mix`).
  template <class L>
  KJ_INLINE Pair<SCdf, Arr<u16, 16> > mean_mix(const STable& t2, const STable& t3, usize i, usize j, usize k, u16 w) const {
    const Arr<u16, 16>& a = cdf[i]._0;
    Arr<Arr<u16, 16>, 2> md = L::mix(t2.cdf[j]._0, t3.cdf[k]._0, w);
    return {SCdf{L::mean2(a, md[0])}, md[1]};
  }

  /// The mean of the three with most of the weight on distribution `j` of `t2` (see
  /// `SLanes::mean3b`).
  template <class L>
  KJ_INLINE SCdf mean3b(const STable& t2, const STable& t3, usize i, usize j, usize k) const {
    return SCdf{L::mean3b(cdf[i]._0, t2.cdf[j]._0, t3.cdf[k]._0)};
  }

  /// As `sym2` with three distributions, coding with their mean `m` (`mean_mix` or `mean3b`,
  /// which may be computed before it is known whether the symbol is coded, so that it is ready).
  template <class I>
  KJ_INLINE usize sym3(STable& t2, STable& t3, I& io, const SCdf& m, usize i, usize j, usize k, usize n, usize s) {
    SCdf& c1 = cdf[i];
    u8& k1 = cnt[i];
    SCdf& c2 = t2.cdf[j];
    u8& k2 = t2.cnt[j];
    SCdf& c3 = t3.cdf[k];
    u8& k3 = t3.cnt[k];
    s = io.code(m, s);
    KJ_ST(*this, i, s);
    KJ_ST(t2, j, s);
    KJ_ST(t3, k, s);
    c1.template update<typename I::L>(k1, s, n);
    c2.template update<typename I::L>(k2, s, n);
    c3.template update<typename I::L>(k3, s, n);
    return s;
  }

  /// Reads the table's part of the priors file (see `build_priors`). (Option<()>: true = Some)
  bool load(Slice<u8>& p) {
    if( p.empty() ) {
      return false;
    }
    u8 k0 = p[0];
    Slice<u8> rest = p.subspan(1);
    usize nu = (cdf.size()+7)/8;
    if( rest.size()<nu ) {
      return false;
    }
    Slice<u8> used = rest.subspan(0, nu);
    rest = rest.subspan(nu);
    p = rest;
    for( usize i = 0; i<cdf.size(); i++ ) {
      SCdf& c = cdf[i];
      u8& k = cnt[i];
      if( ((used[i/8]>>(i%8))&1)==0 ) {
        continue;
      }
      usize nb = 2*(n-1);
      if( p.size()<nb ) {
        return false;
      }
      Slice<u8> b = p.subspan(0, nb);
      for( usize j = 1; j<n; j++ ) {
        c._0[j] = (u16)((u16)b[2*j-2]|(u16)((u16)b[2*j-1]<<8));
      }
      k = min<u8>(k0, S_LIMIT);
      p = p.subspan(nb);
    }
    return true;
  }
};
