// model_x96.inc -- the model's X96 subbands (model.inc): each channel's, from X96's first subband to
// its last, the core's residuals below band 32 and the 96 kHz band above, against the 64-band
// analysis of a WAV at twice the core's rate (the core pass keeps it, and the core's decoded
// samples: model_smp.inc), the residuals that less the core's, as the encoder makes them (TS 102 114
// 6.2.2); each element coded as the core's are (model_smp.inc, model_side.inc), with histories of
// its own. Without such a WAV, against those alone.

template <int f_DEC, class LV>
struct ModelX96 : ModelSmp<f_DEC, LV> {
  typedef ModelSmp<f_DEC, LV> B;
  using B::ENC;
  using B::c;
  using B::checked;
  using B::xa;
  using B::yc;
  using B::cand;
  using B::side_code;
  using B::side_index;
  using B::abits_code;
  using B::code_cand;
  using B::code_index;
  static constexpr int NB = NSUB96;
  // the subframe's
  int nsmp9, bd9[NCH];          // its samples; whether the channel has the audio's (X9)
  int fb9;                      // its first block in the frame
  S64 X9[NCH][NB][NSMP];        // the audio's subband samples (2^-AQ_F)
  int ac9[NCH][NB], es9[NCH][NB], ec9[NCH][NB], esmax9[NCH];
  S64 lpc9[NCH][NB][4];
  int lpg9[NCH][NB], lpg4_9[NCH][NB];
  int eab9[NCH][NB];            // the energy ABITS was coded against
  int psc9[NCH][NB];            // the scale factor's prediction (1 + it, 0 none)
  // across subframes and frames
  S64 xh9[NCH][NB][4];          // the audio's last 4 (xh9[.][.][0] the last)
  S32 yh9[NCH][NB][4];          // the decoder's
  S32 q1_9[NCH][NB], q2_9[NCH][NB];
  S8 qs9[NCH][NB];
  U8 miss9[NCH][NB];
  U8 lrank9[NCH][NB][VK_N];
  U8 ab_seen9[2][NB][65];       // (as ab_seen, at the 6-bit table's energies)
  int hm9[NCH];
  // the subband's last values (1 + them, 0 none): PMODE, predictor, ABITS, scale factor, its
  // prediction, VQ vector, joint scale factor (+ 129), energy
  S32 hpm[NCH][NB], hpv[NCH][NB], hab[NCH][NB], hsc[NCH][NB], hps[NCH][NB], hvq[NCH][NB], hjs[NCH][NB], hen[NCH][NB];
  S32 jem[NCH][NB];  // and the joint scale factor's running mean (in 256ths; each new one 1/8 of it)
  U32 jds_e[2];      // (since format 240 the joint scales' two guesses' recent misses)
  // (since format 250, a channel the WAV doesn't bind: its scale factors by x96_sfit()'s fits, one for each kind of
  // subband, by its bits, its VQ or neither) the scale factor two subframes before (1 + it, 0 none); each fit's sums
  // (their lower triangle), weights, its residuals' mean magnitude, in all and by the class of the subband below's
  // distance from its value, their counts, and how often the last and its value rounded were right
  static constexpr int SF9_V = 10, SF9_N = 2 * SF9_V + 3;
  static constexpr double SF9_LAM = 0.999, SF9_RID = 0.03, SF9_SC = 0.85;
  static constexpr U32 SF9_TA = 8;
  S32 hsc2[NCH][NB];
  double sf9_r[3][SF9_N * SF9_N], sf9_c[3][SF9_N], sf9_w[3][SF9_N], sf9_m[3], sf9_mc[3][5];
  U32 sf9_n[3], sf9_nc[3][5], sf9_t[3][2];
  // (since format 251, a channel the WAV doesn't bind) its HF VQ indexes by a mixture as the core's (x96_hfvq_nw()):
  // how often each entry has been the index in the stream, in the subband, in the channel's subband and in the stream
  // where the subband's scale factor is 0 and where it isn't (count trees as the core's hv_t0's, made as first used:
  // the first three by whether they are, the others by hv9_z0); the weights, by the channel and which of the HV9_G
  // guesses there are (made as first used: hv9_wz)
  static constexpr int HV9_G = 6, HV9_K = 4 + 2 * HV9_G;
  U32 hv9_t0[2 * B::HV_N], hv9_tb[NB][2 * B::HV_N], hv9_tc[NCH][NB][2 * B::HV_N], hv9_tq[2][2 * B::HV_N];
  U8 hv9_bz[NB], hv9_cz[NCH][NB], hv9_wz[NCH], hv9_z0;
  double hv9_w[NCH][1 << HV9_G][HV9_K];
  // its ADPCM predictors by the LPC of the subband's last NW_NY decoded values (x96_pvq_nw()): those (a ring, pyp9
  // the oldest's place; an inactive subband's 0, as its history) and how often each of the three first has been the
  // predictor in the channel (as the core's pvt)
  S32 py9[NCH][NB][B::NW_NY];
  U8 pyp9[NCH][NB];
  U32 pvt9[NCH][3];
  // and its indexes in the core's subbands (x96_qr()): by ABITS 2 up to RQ9_AX (as coded), the class of the core's
  // index at the sample (0, 1 or more in size, none) and the core's step against X96's (RQ9_NR quarters of doublings
  // from 2^-4 up), the counts of each decision's 0s and 1s (RQ9_NN of them: v 0, its sign, its size past 1, 2 and 3
  // on, one set for each sign), halved at RQ9_LIM
  static constexpr int RQ9_AX = 4, RQ9_NR = 32, RQ9_NN = 8;
  static constexpr U32 RQ9_LIM = 4096;
  U16 rq9_n[RQ9_AX - 1][4][RQ9_NR][RQ9_NN][2];
  // A subband without bits is the decoder's noise: FFmpeg's, its generator's draws times the scale
  // factor (FFmpeg's rand_x96(): a linear congruential generator from 1 at the decoder's start, each
  // subframe's subbands without bits drawing their samples in turn, where the scale factor is above
  // 1), so where that is the decoder, the scale factor is the entry whose draws lie nearest the
  // audio's values (`96-24.dts`'s 99.7% of those). The generator's state xor 1 (its seed at 0), and
  // within the subframe at the next subband; how often the rule before was right, and the noise's
  // (where they differ), the noise's taken where it has been right more often, by a margin
  U32 lcg_, lcg_run;
  U32 lcg_ab;  // (and as the ABITS guess it: x96_ab_search())
  U32 lcg_r[2];
  static S32 lcg_next(U32& st) {
    st = 1103515245u * st + 12345u;
    return (S32)(st & 0x7fffffff) - 0x40000000;
  }
  U64 n_smp9, n_hit9, n_sf9, n_sfhit9;  // (-s: X96's samples and scale factors, those the audio predicted)
  // how often x96_scale()'s rules were the stream's, by the subband's kind (halved as they grow);
  // where the search was tried and found one, how often they and it were (sfq9, halved the same);
  // the search's tries (to 2048)
  U32 sfr9[3][2], sfq9[3][3], ss9_n;
  // how often the ABITS' first guess was right, and the bit allocation search's (halved as they
  // grow); the search's tries (to 2048); the ABITS (-s: and those the search said, those right)
  U32 ab9r[2], ab9_n;
  U64 n_ab9, n_abs9, n_abhit9;

  // the step size times scale factor of channel ch's subband b (its ABITS 2 up: the quantizer's
  // ABITS + 1; no adjustment)
  static INLINE S64 x96_ss(const X96Sub& s, int ch, int b) {
    return (S64)LOSSY_QUANT[s.abits[ch][b] - 1] * SF6[s.scale[ch][b] & 63];
  }

  // the subframe sf starts (X96's pass): each bound channel's audio from the frame's analysis, less
  // the core's decoded samples below band 32; their LPC, autocorrelation, energy and how it goes
  void x96_subframe(const CoreRec& r, int sf) {
    const CoreSub& cs = r.sub[sf];
    lcg_run = lcg_ab = lcg_;
    fb9 = r.nblk;
    B::sst = 0;
    nsmp9 = cs.nssc * 8;
    for (int ch = 0; ch < NCH; ch++) bd9[ch] = 0;
    if (!B::x96a) return;
    const int fb = r.nblk, n = nsmp9;
    for (int ch = 0; ch < r.npchs; ch++) {
      if (!B::bind.bound(ch, B::wav->nch)) continue;
      bd9[ch] = 1;
      esmax9[ch] = 0;
      for (int b = r.x96start; b < r.x96nsubs[ch]; b++) {
        S64* x = X9[ch][b];
        for (int j = 0; j < n; j++) x[j] = xa[ch][b][fb + j] - (b < NSUB ? shl64(yc[ch][b][fb + j], AQ_F) : 0);
        S64 h[4 + NSMP];
        for (int k = 0; k < 4; k++) h[3 - k] = xh9[ch][b][k];
        for (int j = 0; j < n; j++) h[4 + j] = x[j];
        lpc4(h, 4 + n, lpc9[ch][b], &lpg9[ch][b], &lpg4_9[ch][b]);
        S128 e = 0, cr = (S128)x[0] * xh9[ch][b][0], ee[NSSF] = {0, 0, 0, 0};
        for (int j = 0; j < n; j++) {
          e += (S128)x[j] * x[j];
          ee[j >> 3] += (S128)x[j] * x[j];
          if (j) cr += (S128)x[j] * x[j - 1];
        }
        ac9[ch][b] = ratio_bucket(cr, e, 8);
        int near;
        es9[ch][b] = 1 + scale_pred(x, n, SF6, SF6_N, &near);
        int up = 0;
        for (int k = 1; k < cs.nssc; k++) {
          const S128 a = ee[k - 1] + 1, z = ee[k];
          int hh = 0;
          while (hh < 7 && z > (a << (hh + 1))) hh++;
          if (z > a && hh + 1 > up) up = hh + 1;
        }
        ec9[ch][b] = cs.nssc > 1 ? 1 + up : 0;
        esmax9[ch] = imax(esmax9[ch], es9[ch][b]);
      }
    }
  }

  // the audio's values a scale factor scales (into v: the subframe's samples of channel ch's
  // subband b, less the ADPCM prediction where it predicts, the open loop's)
  int x96_values(const X96Sub& s, int ch, int b, S64* v) {
    S64 h[4] = {xh9[ch][b][0], xh9[ch][b][1], xh9[ch][b][2], xh9[ch][b][3]};
    const int pm = s.pmode[ch][b], pvq = s.pvq[ch][b];
    for (int j = 0; j < nsmp9; j++) {
      const S64 x = X9[ch][b][j];
      v[j] = pm ? x - adpcm_pred_x(pvq, h) : x;
      h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = x;
    }
    return nsmp9;
  }
  // The core's values in channel ch's subband b over the subframe, where X96 codes it too and the
  // core has little of the decode's (jx_low(): a 96/24 stream's top subbands, where its own
  // decimation to 48 kHz left the core little and X96's step is many times the core's, 35-85 in
  // `96-24.dts`'s subband 31), before the core's ABITS and scale factors say X96's lattice: the
  // decode less X96's values, on the lattice of its last ABITS there (its 3 levels where it was a
  // vector) at its last scale factor or within JC_W9 of it, the coarsest that leaves each value within
  // an eighth of its step (into y, 2^-AQ_F); false where none does
  static constexpr int JC_W9 = 3;
  bool jx_core_values(const CoreRec& r, int ch, int b, S64* y) {
    const int n = B::nsmp, i9 = hsc[ch][b] - 1;
    if (hab[ch][b] < 2 || i9 < 0) return false;
    const int a9 = hab[ch][b] - 1 >= 2 ? hab[ch][b] - 1 : 2;  // (as coded: the quantizer's ABITS + 1)
    const S64* w = B::X[ch][b];
    S64 lo, hi, best = -1, yy[NSMP];
    x96_range(r, ch, a9 - 1, lo, hi);
    for (int i = imax(0, i9 - JC_W9); i <= imin(SF6_N - 1, i9 + JC_W9); i++) {
      const S64 s9 = (S64)LOSSY_QUANT[a9 - 1] * SF6[i], u = shl64(dequantize(1, s9), AQ_F);
      if (s9 <= best || u <= 0) continue;
      bool ok = true;
      for (int j = 0; j < n && ok; j++) {
        S128 dd;
        S64 o;
        yy[j] = w[j] - shl64(dequantize((S32)requant(w[j], s9, lo, hi, &dd, &o), s9), AQ_F);
        ok = 8 * (yy[j] < 0 ? -yy[j] : yy[j]) <= u;
      }
      if (ok) best = s9, memcpy(y, yy, sizeof yy);
    }
    return best > 0;
  }
  // Of the K ADPCM predictors nearest by their distances d (the first of equals the lower), in turn,
  // from a heap of all 4096 (the one that fits is mostly near the start), the first that fits(); -1
  // none
  template <class F>
  int pv_first_fit(const S64* d, int K, F fits) {
    int* const top = B::pvtop;
    auto less = [&](int p, int q) { return d[p] < d[q] || (d[p] == d[q] && p < q); };
    auto sift = [&](int i, int m) {
      const int t = top[i];
      for (;;) {
        const int l = 2 * i + 1;
        if (l >= m) break;
        const int c = l + 1 < m && less(top[l + 1], top[l]) ? l + 1 : l;
        if (!less(top[c], t)) break;
        top[i] = top[c], i = c;
      }
      top[i] = t;
    };
    for (int q = 0; q < 4096; q++) top[q] = q;
    for (int i = 4096 / 2 - 1; i >= 0; i--) sift(i, 4096);
    for (int k = 0, hn = 4096; k < K; k++) {
      const int qk = top[0];
      top[0] = top[--hn];
      sift(0, hn);
      if (fits(qk)) return qk;
    }
    return -1;
  }
  // the same, up to nmax of them (into out, in turn), looking at most `after` past the first: how many
  template <class F>
  int pv_fits(const S64* d, int K, F fits, int* out, int nmax, int after) {
    int* const top = B::pvtop;
    auto less = [&](int p, int q) { return d[p] < d[q] || (d[p] == d[q] && p < q); };
    auto sift = [&](int i, int m) {
      const int t = top[i];
      for (;;) {
        const int l = 2 * i + 1;
        if (l >= m) break;
        const int c = l + 1 < m && less(top[l + 1], top[l]) ? l + 1 : l;
        if (!less(top[c], t)) break;
        top[i] = top[c], i = c;
      }
      top[i] = t;
    };
    for (int q = 0; q < 4096; q++) top[q] = q;
    for (int i = 4096 / 2 - 1; i >= 0; i--) sift(i, 4096);
    int n = 0, stop = K;
    for (int k = 0, hn = 4096; k < stop; k++) {
      const int qk = top[0];
      top[0] = top[--hn];
      sift(0, hn);
      if (!fits(qk)) continue;
      out[n++] = qk;
      if (n == nmax) break;
      if (n == 1) stop = imin(K, k + 1 + after);
    }
    return n;
  }
  // The first ADPCM predictor of the K nearest by d (the core's values' own LPC's distances) whose
  // prediction, the decoder's from its last 4 samples and the values y (each to its nearest unit),
  // leaves every value exactly on a lattice of the core's last ABITS there, at a scale factor within
  // JC_WC of its last (the decoder's dequantized indexes: an encoder's ADPCM had them so); -1 none
  static constexpr int JC_WC = 12;
  int jx_core_fit(const CoreRec& r, int ch, int b, const S64* y, const S64* d, int K) {
    const int n = B::nsmp, a = B::hist.abits[ch][b] - 1, si = B::hist.scale[ch][b] - 1;
    if (a < 1 || si < 0) return -1;
    S64 lo, hi, ss[2 * JC_WC + 1];
    S32 unit[2 * JC_WC + 1], yi[NSMP];
    int nl = 0;
    quant_range(r, ch, a, lo, hi);
    for (int i = imax(0, si - JC_WC); i <= imin(sf_entries(r.shuff[ch]) - 1, si + JC_WC); i++) {
      const S64 st = step_for(r, ch, a, i);
      if (st > 0) ss[nl] = st, unit[nl++] = dequantize(1, st);
    }
    if (!nl) return -1;
    const bool tri = lo == -1 && hi == 1;  // (3 levels: every value not 0 is the unit, one lattice's)
    for (int j = 0; j < n; j++) yi[j] = (S32)((y[j] + ((S64)1 << (AQ_F - 1))) >> AQ_F);
    return pv_first_fit(d, K, [&](int qk) {
      S32 h[4];
      memcpy(h, B::yh[ch][b], sizeof h);
      U32 alive = (1u << nl) - 1;  // (the lattices it may be on)
      for (int j = 0; j < n && alive; j++) {
        const S32 x = yi[j] - adpcm_pred(qk, h);
        h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = yi[j];
        if (!x) continue;
        if (tri) {
          const S32 ax = x < 0 ? -x : x;
          U32 m = 0;
          for (int t = 0; t < nl; t++) m |= (U32)(unit[t] == ax) << t;
          alive &= m;
          continue;
        }
        for (int t = 0; t < nl; t++) {
          S128 dd;
          S64 o;
          if (alive >> t & 1 && dequantize((S32)requant(shl64(x, AQ_F), ss[t], lo, hi, &dd, &o), ss[t]) != x)
            alive &= ~(1u << t);
        }
      }
      return alive != 0;
    });
  }
  // Every vector X96's decoder makes of the code book's entries' first 16 values at each scale
  // factor from 1 to 62 (FFmpeg's (e sc + 8) >> 4), in a hash table of their values (chained, made
  // the first time it is needed, once for both its users: vq_made()), so that a vector's makers are
  // found at once. (Which of a vector's makers its chain finds first, and so its hash, decide
  // nothing: made() is whether one of them is it, value by value. The hash is the one 16 values at
  // once make cheaply, their sum times odd constants, mixed (16 64-bit steps before): the table
  // made in a fifth of the instructions, the same output)
  struct VqMade {
    static constexpr int N = 62 * 1024, NB = 1 << 17;
    U32 hh[N];        // (each's hash)
    S32 head[NB], next[N];
    static U32 hash(const S32* z) {
      alignas(32) static const U32 HC[16] = {0x9E3779B1u, 0xDAA66D13u, 0x17156075u, 0x538453D7u, 0x8FF34739u, 0xCC623A9Bu,
                                             0x08D12DFDu, 0x4540215Fu, 0x81AF14C1u, 0xBE1E0823u, 0xFA8CFB85u, 0x36FBEEE7u,
                                             0x736AE249u, 0xAFD9D5ABu, 0xEC48C90Du, 0x28B7BC6Fu};
#ifdef DTSD_AVX2
      const __m256i a = _mm256_mullo_epi32(_mm256_loadu_si256((const __m256i*)z), _mm256_load_si256((const __m256i*)HC));
      const __m256i b = _mm256_mullo_epi32(_mm256_loadu_si256((const __m256i*)(z + 8)), _mm256_load_si256((const __m256i*)(HC + 8)));
      __m128i t = _mm_add_epi32(_mm256_castsi256_si128(_mm256_add_epi32(a, b)), _mm256_extracti128_si256(_mm256_add_epi32(a, b), 1));
      t = _mm_add_epi32(t, _mm_shuffle_epi32(t, 0x4E));
      U32 h = (U32)_mm_cvtsi128_si32(_mm_add_epi32(t, _mm_shuffle_epi32(t, 0xB1)));
#else
      U32 h = 0;
      for (int j = 0; j < 16; j++) h += (U32)z[j] * HC[j];
#endif
      h ^= h >> 16, h *= 0x85EBCA6Bu, h ^= h >> 13, h *= 0xC2B2AE35u;  // (murmur3's finalizer)
      return h ^ h >> 16;
    }
    static void make(int m, S32* z) {  // (made m: scale factor 1 + m / 1024, entry m % 1024)
      const S64 sc = SF6[1 + m / 1024];
      const S8* q = HF_VQ[m % 1024];
#ifdef DTSD_AVX2  // (16 at once: e sc + 8 within 2^31, as the entries within 128 and the scale factors 2^23)
      const __m256i v = _mm256_set1_epi32((S32)sc), r8 = _mm256_set1_epi32(8);
      const __m128i q16 = _mm_loadu_si128((const __m128i*)q);
      const __m256i a = _mm256_cvtepi8_epi32(q16), b = _mm256_cvtepi8_epi32(_mm_srli_si128(q16, 8));
      _mm256_storeu_si256((__m256i*)z, _mm256_srai_epi32(_mm256_add_epi32(_mm256_mullo_epi32(a, v), r8), 4));
      _mm256_storeu_si256((__m256i*)(z + 8), _mm256_srai_epi32(_mm256_add_epi32(_mm256_mullo_epi32(b, v), r8), 4));
#else
      for (int j = 0; j < 16; j++) z[j] = (S32)((q[j] * sc + 8) >> 4);
#endif
    }
    VqMade() {
      for (int b = 0; b < NB; b++) head[b] = -1;
      for (int m = N - 1; m >= 0; m--) {  // (each chain in order)
        S32 z[16];
        make(m, z);
        hh[m] = hash(z);
        next[m] = head[hh[m] & (NB - 1)], head[hh[m] & (NB - 1)] = m;
      }
    }
    // whether the vector z (16 values) is one of an entry's at a scale factor in i0..i1
    bool made(const S32* z, int i0, int i1) const {
      const U32 h = hash(z);
      for (int m = head[h & (NB - 1)]; m >= 0; m = next[m]) {
        const int i = 1 + m / 1024;
        if (hh[m] != h || i < i0 || i > i1) continue;
        S32 y[16];
        make(m, y);
        if (!memcmp(y, z, sizeof y)) return true;
      }
      return false;
    }
  };
  // X96's ADPCM predictor in channel ch's subband b, a decoded WAV's: those of the K nearest by d
  // (its LPC's) whose prediction, the decoder's from the decode's own last 4 values (its history,
  // yh9, isn't the decoder's after a subband of FFmpeg's noise), leaves every one of the decode's
  // values (to the nearest unit) exactly a vector of the code book's at a scale factor within XP_W of
  // its last there (VqMade's), or on the lattice of its last ABITS, where a quantizer's, at those
  // scale factors: to XF_N of them, in turn, into fl; how many
  static constexpr int XP_W = 6;
  static constexpr int XF_N = 32, XF_AFTER = 1024;
  static const VqMade& vq_made() {
    static const VqMade vm;
    return vm;
  }
  int x96_pvq_fit(const CoreRec& r, int ch, int b, const S64* d, int K, int* fl) {
    const VqMade& vm = vq_made();
    const int n = nsmp9, i9 = hsc[ch][b] - 1, a9 = hab[ch][b] - 1;
    if (i9 < 0 || n != 16) return 0;
    const S64 half = (S64)1 << (AQ_F - 1);
    S32 yi[NSMP], h0[4];
    for (int j = 0; j < n; j++) yi[j] = (S32)((X9[ch][b][j] + half) >> AQ_F);
    for (int k = 0; k < 4; k++) h0[k] = (S32)((xh9[ch][b][k] + half) >> AQ_F);
    int ni = 0, si[2 * XP_W + 1];
    for (int i = imax(1, i9 - XP_W); i <= imin(SF6_N - 2, i9 + XP_W); i++) si[ni++] = i;
    S64 lo = 0, hi = 0, ss[2 * XP_W + 1];
    int nl = 0;
    if (a9 >= 2) {
      x96_range(r, ch, a9 - 1, lo, hi);
      for (int t = 0; t < ni; t++) ss[nl++] = (S64)LOSSY_QUANT[a9 - 1] * SF6[si[t]];
    }
    const int f = pv_fits(d, K, [&](int qk) {
      S32 x[NSMP], h[4] = {h0[0], h0[1], h0[2], h0[3]};
      for (int j = 0; j < n; j++) {
        x[j] = yi[j] - adpcm_pred(qk, h);
        h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = yi[j];
      }
      if (ni && vm.made(x, si[0], si[ni - 1])) return true;
      for (int t = 0; t < nl; t++) {
        int j = 0;
        for (S128 dd; j < n; j++) {
          S64 o;
          if (dequantize((S32)requant(shl64(x[j], AQ_F), ss[t], lo, hi, &dd, &o), ss[t]) != x[j]) break;
        }
        if (j == n) return true;
      }
      return false;
    }, fl, XF_N, XF_AFTER);
    // (else, where the last scale factor was within XP_W of 0, those whose prediction leaves the
    // values a vector at scale factor 0, whose vectors are a few small ones (FFmpeg's: each value of
    // the entry, times 1, over 16, rounded), which VqMade leaves out: `96-24.dts`'s 169 predictors
    // at 0 all such, 69 the first of them; its core 0.1% smaller)
    if (f || i9 > XP_W) return f;
    static const VqZero vz;
    return pv_fits(d, K, [&](int qk) {
      S32 x[NSMP], h[4] = {h0[0], h0[1], h0[2], h0[3]};
      for (int j = 0; j < n; j++) {
        x[j] = yi[j] - adpcm_pred(qk, h);
        h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = yi[j];
      }
      return vz.made(x);
    }, fl, XF_N, XF_AFTER);
  }
  // the vectors of the code book at scale factor 0, a hash of each (VqMade's, of its distinct ones)
  struct VqZero {
    static constexpr int NB = 1 << 12;
    S32 v[1024][16], head[NB], next[1024];
    U32 hh[1024];
    int n;
    VqZero() : n(0) {
      for (int b = 0; b < NB; b++) head[b] = -1;
      for (int k = 0; k < 1024; k++) {
        S32 z[16];
        for (int j = 0; j < 16; j++) z[j] = (S32)((HF_VQ[k][j] * (S64)SF6[0] + 8) >> 4);
        if (made(z)) continue;
        memcpy(v[n], z, sizeof z);
        hh[n] = VqMade::hash(z);
        next[n] = head[hh[n] & (NB - 1)], head[hh[n] & (NB - 1)] = n;
        n++;
      }
    }
    bool made(const S32* z) const {
      const U32 h = VqMade::hash(z);
      for (int m = head[h & (NB - 1)]; m >= 0; m = next[m])
        if (hh[m] == h && !memcmp(v[m], z, sizeof v[m])) return true;
      return false;
    }
  };
  // Where X96 codes the subband by its vectors instead, the decode less a vector of the code book's
  // at a scale factor within JV_W of X96's last there, as its decoder makes them (FFmpeg's), where
  // every value left is within 4 of the core's last units of 0: those of each (into y, the nearest
  // first; `96-24.dts`'s subband 31: 1 of them mostly, the vector X96's 88% of the time); how many,
  // none where more than JV_N
  static constexpr int JV_W = 2, JV_N = 4;
  int jx_core_vqs(const CoreRec& r, int ch, int b, S64 (*y)[NSMP]) {
    const int i9 = hsc[ch][b] - 1, ca = B::hist.abits[ch][b] - 1, cs = B::hist.scale[ch][b] - 1;
    if (i9 < 0 || ca < 1 || cs < 0 || B::nsmp != 16) return 0;
    const S64 u = dequantize(1, step_for(r, ch, ca, cs)), lim = 4 * u;
    if (u <= 0) return 0;
    S32 d[16];
    for (int j = 0; j < 16; j++) d[j] = (S32)((B::X[ch][b][j] + ((S64)1 << (AQ_F - 1))) >> AQ_F);
    int n = 0;
    S64 ms[JV_N];
    for (int i = imax(1, i9 - JV_W); i <= imin(SF6_N - 2, i9 + JV_W); i++)
      for (int k = 0; k < 1024; k++) {
        S64 m = 0, yy[16];
        int j = 0;
        for (; j < 16; j++) {
          const S64 e = d[j] - ((HF_VQ[k][j] * (S64)SF6[i] + 8) >> 4), a = e < 0 ? -e : e;
          if (a > lim) break;
          m = a > m ? a : m, yy[j] = e;
        }
        if (j < 16) continue;
        if (n == JV_N) return 0;
        int at = n++;  // (in order of the largest value left)
        while (at > 0 && ms[at - 1] > m) ms[at] = ms[at - 1], memcpy(y[at], y[at - 1], sizeof y[0]), at--;
        ms[at] = m;
        for (int jj = 0; jj < 16; jj++) y[at][jj] = shl64(yy[jj], AQ_F);
      }
    return n;
  }
  // the core's values of channel ch's subband b as they may be (jc: the subframe's, each subband's
  // found once): jx_core_values()'s (jc_lat), else jx_core_vqs()'s; how many (into *y)
  S64 jc_y[NCH][NSUB][JV_N][NSMP];
  S8 jc_n[NCH][NSUB], jc_lat[NCH][NSUB];
  U32 jc_sf[NCH][NSUB];
  U32 jc_key;  // (the subframe's: jc_sf's where they are this one's)
  int jx_core_cands(const CoreRec& r, int ch, int b, S64 (**y)[NSMP]) {
    *y = jc_y[ch][b];
    if (jc_sf[ch][b] == jc_key) return jc_n[ch][b];
    jc_sf[ch][b] = jc_key;
    jc_lat[ch][b] = jx_core_values(r, ch, b, jc_y[ch][b][0]);
    jc_n[ch][b] = (S8)(jc_lat[ch][b] ? 1 : jx_core_vqs(r, ch, b, jc_y[ch][b]));
    return jc_n[ch][b];
  }
  // Whether the core's values of channel ch's subband b, the decode less X96's (jx_core_cands()),
  // lie exactly on a lattice of the core's last ABITS there, at a scale factor within JC_WC of its
  // last, as they are (a subband that doesn't predict: 1; X96's vectors', any of theirs: `96-24.dts`'s
  // core 0.4% smaller); -1 where they aren't known
  int jx_core_plain(const CoreRec& r, int ch, int b) {
    S64(*ys)[NSMP];
    const int nc = jx_core_cands(r, ch, b, &ys);
    const int n = B::nsmp, a = B::hist.abits[ch][b] - 1, si = B::hist.scale[ch][b] - 1;
    if (!nc || a < 1 || si < 0) return -1;
    S64 lo, hi;
    quant_range(r, ch, a, lo, hi);
    for (int c = 0; c < nc; c++) {
      S32 yi[NSMP];
      bool any = false;
      for (int j = 0; j < n; j++) yi[j] = (S32)((ys[c][j] + ((S64)1 << (AQ_F - 1))) >> AQ_F), any |= yi[j] != 0;
      if (!any) return 1;
      for (int i = imax(0, si - JC_WC); i <= imin(sf_entries(r.shuff[ch]) - 1, si + JC_WC); i++)
        if (jx_on_lattice(yi, n, step_for(r, ch, a, i), lo, hi)) return 1;
    }
    return 0;
  }
  // whether the values x (n) are each exactly an index's at step and scale st (in lo..hi)
  static bool jx_on_lattice(const S32* x, int n, S64 st, S64 lo, S64 hi) {
    if (st <= 0) return false;
    for (int j = 0; j < n; j++) {
      S128 dd;
      S64 o;
      if (dequantize((S32)requant(shl64(x[j], AQ_F), st, lo, hi, &dd, &o), st) != x[j]) return false;
    }
    return true;
  }
  // The core's scale factor of channel ch's subband b (its ABITS and predictor coded) where the
  // core's values are known (jx_core_cands()): the first whose lattice they lie on exactly, less
  // the decoder's prediction (X96's vectors': of the first of them one fits, `96-24.dts`'s core 0.6%
  // smaller); -1 none (or where they are all predicted, saying no scale factor)
  int jx_core_scale(const CoreRec& r, const CoreSub& s, int ch, int b) {
    S64(*ys)[NSMP];
    const int nc = jx_core_cands(r, ch, b, &ys), n = B::nsmp, a = s.abits[ch][b], nt = sf_entries(r.shuff[ch]);
    S64 lo, hi;
    quant_range(r, ch, a, lo, hi);
    for (int c = 0; c < nc; c++) {  // (X96's vectors': the first whose values a scale factor's lattice fits)
      S32 x[NSMP], h[4];
      memcpy(h, B::yh[ch][b], sizeof h);
      bool any = false;
      for (int j = 0; j < n; j++) {
        const S32 yi = (S32)((ys[c][j] + ((S64)1 << (AQ_F - 1))) >> AQ_F);
        x[j] = yi - (s.pmode[ch][b] ? adpcm_pred(s.pvq[ch][b], h) : 0);
        h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = yi;
        any |= x[j] != 0;
      }
      if (!any) continue;
      for (int i = 0; i < nt; i++)
        if (jx_on_lattice(x, n, step_for(r, ch, a, i), lo, hi)) return i;
    }
    return -1;
  }
  // Whether X96's decode of channel ch's subband b is, as it is, a vector of the code book's at a
  // scale factor within XP_W of its last there (VqMade's) or on the lattice of its last ABITS at
  // one (a subband that doesn't predict: 1); -1 where its last isn't known
  int x96_plain(const CoreRec& r, int ch, int b) {
    const VqMade& vm = vq_made();
    const int n = nsmp9, i9 = hsc[ch][b] - 1, a9 = hab[ch][b] - 1;
    if (i9 < 0 || n != 16 || a9 < 0) return -1;
    S32 yi[NSMP];
    bool any = false;
    for (int j = 0; j < n; j++) yi[j] = (S32)((X9[ch][b][j] + ((S64)1 << (AQ_F - 1))) >> AQ_F), any |= yi[j] != 0;
    if (!any) return 1;
    const int i0 = imax(1, i9 - XP_W), i1 = imin(SF6_N - 2, i9 + XP_W);
    if (vm.made(yi, i0, i1)) return 1;
    if (a9 >= 2) {
      S64 lo, hi;
      x96_range(r, ch, a9 - 1, lo, hi);
      for (int i = i0; i <= i1; i++)
        if (jx_on_lattice(yi, n, (S64)LOSSY_QUANT[a9 - 1] * SF6[i], lo, hi)) return 1;
    }
    return 0;
  }
  // Channel ch's subband b's ADPCM predictor v where jx_core_cands() says the core's values: by
  // their own LPC, the first of jx_core_fit()'s 1024 first (code_pvq2()); X96's vectors', the first
  // values that one fits (`96-24.dts`'s core 3.6% smaller), or false where none does (*v as it was)
  bool code_pvq_core(const CoreRec& r, int ch, int b, S64& v) {
    S64(*ys)[NSMP];
    const int nc = jx_core_cands(r, ch, b, &ys), n = B::nsmp;
    for (int c = 0; c < nc; c++) {
      S64 x[4 + NSMP], al[4];
      int g, g4;
      for (int k = 0; k < 4; k++) x[3 - k] = shl64(B::yh[ch][b][k], AQ_F);
      for (int j = 0; j < n; j++) x[4 + j] = ys[c][j];
      lpc4(x, 4 + n, al, &g, &g4);
      S64* const d = B::pvqd;
      pvq_dists(al, d);
      const int fit = jx_core_fit(r, ch, b, ys[c], d, 1024);
      if (fit < 0 && !jc_lat[ch][b]) continue;
      v = B::code_pvq2(al, d, fit, (int)v, ch, b, g, B::lrank[ch][b][VK_PVQ], B::lrank[ch][b][VK_PVE]);
      return true;
    }
    return false;
  }

  // how the encoder would gain by predicting channel ch's subband b (as ModelSmp's pmode_gain())
  int x96_pmode_gain(int ch, int b) {
    const int k = lpg4_9[ch][b];
    if (k < 2 || k > 9) return k < 2 ? 0 : 9;
    S64* const d = this->pvqd;
    pvq_dists(lpc9[ch][b], d);
    const int bq = this->pvq_first(lpc9[ch][b], d);
    return clip(pvq_gain4(bq, xh9[ch][b], X9[ch][b], nsmp9) - 2, 1, 8);
  }

  // An element of X96's (fid: the core's names) of channel ch's subband b (j: the sample, or the VQ
  // vector's pair of subsubframes), its value v in lo..hi
  S64 x96_code(const CoreRec& r, int sf, int fid, int ch, int b, int j, S64 v, S64 lo, S64 hi) {
    const X96Sub& s = r.xs[sf];
    const int bd = bd9[ch], b0 = r.x96start;
    switch (fid) {
      case F_PMODE:  // (a decoded WAV's where the decode is, as it is, a vector or on a lattice X96's last ABITS
                     // there makes, x96_plain(), as the core's that fit one: `96-24.dts`'s core 0.2% smaller)
        if (bd && B::ss_rule() && hab[ch][b] >= 2 && x96_plain(r, ch, b) > 0)
          return side_code(SF_PMSR, ch, b, v, 0, 1, 1, hpm[ch][b], b > b0 ? s.pmode[ch][b - 1] + 1 : 0, 0,
                           imin(lpg4_9[ch][b], 27), x96_pmode_gain(ch, b));
        return side_code(SF_PMODE, ch, b, v, 0, 1, 1, hpm[ch][b], b > b0 ? s.pmode[ch][b - 1] + 1 : 0, bd ? ac9[ch][b] : 8,
                         bd ? imin(lpg4_9[ch][b], 27) : 0, bd ? x96_pmode_gain(ch, b) : 9);
      case F_PVQ:
        if (bd) {
          S64* const d = this->pvqd;
          pvq_dists(lpc9[ch][b], d);
          // (a decoded WAV's: the first by its LPC that fits, x96_pvq_fit(), first: `96-24.dts`'s X96
          // predictors 1078 bytes to 483, its core 1.6% smaller)
          // (where several fit, as where X96's values are a few small ones, the first XF_N of them
          // first, in turn: `96-24.dts`'s X96 predictors 487 bytes to 233 with the fit at scale
          // factor 0, subband 43's 374 to 157; its core 0.8% smaller, 1.3% slower)
          int fl[XF_N];
          const int nf = B::ss_rule() ? x96_pvq_fit(r, ch, b, d, 1024, fl) : 0;
          return this->code_pvq2(lpc9[ch][b], d, nf ? fl[0] : -1, (int)v, ch, b, lpg9[ch][b], lrank9[ch][b][VK_PVQ],
                                 lrank9[ch][b][VK_PVE], fl + 1, nf > 1 ? nf - 1 : 0);
        }
        return x96_pvq_nw(r, s, ch, b, (int)v);
      case F_ABITS: {  // (0 none, 1 VQ, else the quantizer's ABITS + 1: against the audio's energy, as ModelSmp's)
        int e = bd ? es9[ch][b] : 0;
        if (e && s.pmode[ch][b]) {
          S64 x[NSMP];
          int near;
          const int n = x96_values(s, ch, b, x);
          e = 1 + scale_pred(x, n, SF6, SF6_N, &near);
        }
        eab9[ch][b] = e;
        const int le = hen[ch][b];
        const int de = e && le ? dvar(e - le) : 9;
        const int ls = hsc[ch][b] && hps[ch][b] ? dvar(hsc[ch][b] - hps[ch][b]) : 9;
        const int lbd = b > b0 && hab[ch][b - 1] ? dvar(s.abits[ch][b - 1] - (hab[ch][b - 1] - 1)) : 9;
        int nb = 9, mx = 16;
        if (e) {
          const int n1 = b > b0 ? es9[ch][b - 1] : 0, n2 = b + 1 < r.x96nsubs[ch] ? es9[ch][b + 1] : 0;
          nb = clip((e - imax(n1, n2)) / 2, -4, 4) + 4;
          mx = imin((esmax9[ch] - e) / 4, 15);
        }
        U8* const sn = e ? &ab_seen9[s.pmode[ch][b]][b][imin(e, 64)] : nullptr;
        int nn = 15;
        if (sn && *sn) {
          const U8 *lo_ = sn - 1, *hi_ = e < 64 ? sn + 1 : nullptr;
          const int a = e > 1 && *lo_ ? clip(*lo_ - *sn, -1, 1) + 1 : 3, z = hi_ && *hi_ ? clip(*hi_ - *sn, -1, 1) + 1 : 3;
          nn = a * 4 + z;
        }
        int sv = sn ? *sn : 0, near_e = 0;
        for (int k = 1; sn && !sv && k <= 2; k++) {
          if (e - k >= 1 && sn[-k]) sv = sn[-k], near_e = 1;
          else if (e + k <= 64 && sn[k]) sv = sn[k], near_e = 1;
        }
        // (the bit allocation search's, x96_ab_search(), where it has been right more often than the
        // first guess without it, by a margin: as sure; `96-24.dts`'s X96 ABITS 1388 bytes to 62, its
        // core 3.2% smaller)
        const S32 og = sv ? sv : hab[ch][b];
        const bool srch = bd && x96_ab_on();
        const int G = srch ? x96_ab_search(r, s, ch, b, (int)hi) : -1;
        S32 Sn = sv;
        int sc = 0;
        if (G >= 0 && x96_ab_rule()) Sn = G + 1, sc = 13 + (G + 1 == og), n_abs9++;
        v = abits_code(ch, b, v, lo, hi, hab[ch][b], b > b0 ? s.abits[ch][b - 1] + 1 : 0, e, de, ls, s.pmode[ch][b], lbd, nb,
                       mx, Sn, near_e ? 14 : nn, sc, 4, 0, 0, 0, 0, 0, -1, -1, B::ss_rule() || x96_ab_rule());
        v = checked(v, lo, hi);
        if (sn) *sn = (U8)(v + 1);
        if (srch) {
          const int ro = og && v == og - 1, rs = G >= 0 ? v == G : ro;
          ab9r[0] += ro, ab9r[1] += rs;
          if (ab9r[0] + ab9r[1] >= 1u << 16) ab9r[0] >>= 1, ab9r[1] >>= 1;
          ab9_n += ab9_n < 2048;
        }
        n_ab9++;
        n_abhit9 += sc && v == G;
        if (bd && !v) {  // (the generator's draws, where the values aren't all within half a unit of 0)
          bool z = true;
          for (int j = 0; j < nsmp9 && z; j++) z = B::jx_near(X9[ch][b][j]);
          if (!z) {
            U32 st = lcg_ab ^ 1;
            for (int j = 0; j < nsmp9; j++) lcg_next(st);
            lcg_ab = st ^ 1;
          }
        }
        return v;
      }
      case F_SCALES:
        return x96_scale(r, s, ch, b, v);
      case F_JOIN_SHUFF:
        return side_code(SF_JSHUFF, ch, 0, v, lo, hi, 0, 0, 0, 8, 0, 9);
      case F_JOIN_SCALES: {  // (against the scale the audio's subband is of its source's, where the source has a level)
        static constexpr int JDS_6 = 5734;
        static constexpr U32 JDS_W = 16384;
        const int src = r.x96joinx[ch] - 1;
        int p = -1, conf = 8, pr = -1;
        if (bd && src >= 0 && bd9[src]) p = x96_joint(r, ch, src, b, &conf, &pr);
        S32 A = p + 65, P = hjs[ch][b], A0 = 0, A1 = 0;  // (coded 128 up: index p is p - 64)
        if (p < 0) {  // (else, the source too quiet to say, 13/16 of the subband's running mean and 3/16
                      // of the subband below's (0 where none): their noise's ratio drifts, `96-24.dts`'s
                      // core 0.9% smaller than by a quarter of the last one and the one below; and where
                      // the two have any power, 4/5 of that and 1/5 of their powers' ratio's, 0.5%)
          // (since format 240 a second guess, less the source's scale factor's move from its last,
          // where it has one, 5734 a step of the 6-bit table's, 2867 of the 7-bit one's: the joint
          // scale follows the source's level where the subband's own level holds; taken where its
          // misses have lately summed to less, jds_e's)
          const int s7 = src >= 0 && r.x96shuff[src] == 6, sm = s7 ? 127 : 63;
          const int ds = src >= 0 && hsc[src][b] ? (s.scale[src][b] & sm) - ((hsc[src][b] - 1) & sm) : 0;
          const int u = 13 * jem[ch][b] + 768 * (b > r.x96nsubs[ch] ? s.jscale[ch][b - 1] : 0);
          auto at = [&](int x) -> S32 {
            return 129 + (pr < 0 ? (x + 2048) >> 12 : (13 * x + 13107 * (pr - 64) + 32768) >> 16);
          };
          A0 = at(u), A1 = at(u - (s7 ? 2867 : JDS_6) * ds);
          A = jds_e[1] < jds_e[0] ? A1 : A0, P = 0;
        }
        const S32 c = side_code(SF_JSCALE, ch, b, v + 128, lo + 128, hi + 128, 0, A, P, conf, 0, 9);
        if (p < 0) {
          jds_e[0] += (U32)(c > A0 ? c - A0 : A0 - c), jds_e[1] += (U32)(c > A1 ? c - A1 : A1 - c);
          if (jds_e[0] + jds_e[1] >= JDS_W) jds_e[0] >>= 1, jds_e[1] >>= 1;
        }
        return c - 128;
      }
      case F_HFVQ:  // (a pair of subsubframes' vector: its 16 samples, at the subband's scale factor)
        if (bd && 16 * j < nsmp9) {
          const int si = s.scale[ch][b] & 63, n = imin(16, nsmp9 - 16 * j);
          const S64 sc = SF6[si];
          // (a predicting subband's values less the open loop's prediction, as the scale factor
          // search's: the decoder adds it to the vector's; `96-24.dts`'s groups 98.2% the first from
          // 95.0%, its core 1.4% smaller)
          S64 xp[NSMP];
          if (s.pmode[ch][b]) x96_values(s, ch, b, xp);
          const S64* x = s.pmode[ch][b] ? &xp[16 * j] : &X9[ch][b][16 * j];
          // (the groups by their nearest entries where the nearest of all lies within 1/64 of the
          // values' energy, as the core's: a decoded WAV's values are the vector's, `96-24.dts`'s
          // groups 95.0% the first from 86.4%, its core 1.4% smaller; else by their centroids)
          S128 md[32], en = 0;
          const S64* dot;
          const double* dd;
          const bool small = hf_dots(x, n, &dot, &dd);
          for (int jj = 0; jj < n; jj++) en += (S128)x[jj] * 16 * ((S128)x[jj] * 16);
          hf_group_mins(dot, small, n, sc, en, md);
          S128 near = en + 1;
          for (int g = 0; g < 32; g++) near = md[g] < near ? md[g] : near;
          const bool mn = near * 64 < en;
          S128 kg[32], og[32];  // (the ranks in the boundary orders, as the core's)
          for (int g = 0; g < 32; g++) cand[g].k = kg[g] = mn ? md[g] : hf_group_dist(g, x, n, sc), cand[g].i = g;
          if (!mn) hf_bound_grp(kg, &HF_GC[0][0], 32, n, false, og);
          const int g = code_cand(32, 5, (int)v >> 5, VK_HFG, ch, b, imin(si >> 3, 15), lrank9[ch][b][VK_HFG], 0, 0, mn ? nullptr : og);
          S128 kv[32], ov[32];
          for (int i = 0; i < 32; i++) cand[i].k = kv[i] = hf_dist(g * 32 + i, x, n, sc), cand[i].i = i;
          hf_bound_vec(kv, g, n, ov);
          return g * 32 + code_cand(32, 5, (int)v & 31, VK_HFV, ch, b, imin(si >> 3, 15), lrank9[ch][b][VK_HFV], 0, 0, ov);
        }
        if (!bd) return x96_hfvq_nw(r, s, ch, b, j, v);
        return side_index(SF_HFVQ, ch, b, v, 10, hvq[ch][b], 8, 0);
      case F_q:
        return x96_q(r, sf, s, ch, b, j, v, lo, hi);
      default:
        fatal("internal error: a field %s in X96", field_name[fid]);
    }
    return v;
  }

  // The joint scale factor (its index, 0-128) of channel ch's subband b nearest the projection of
  // the audio's subband on its source's over the subframe (a decoded WAV's: the decoder's scale),
  // where the source's mean square is 2 or more (in the decoder's units); *conf its log2 less 1 (to
  // 7): how sure. Where it is 1 to 2 (or the projection isn't positive), the one nearest the root of
  // their powers' ratio (by their logs: 3.2 bits a scale there from 4.9; conf 0), and where less,
  // -1 (*pr that one, where either has power: else -1)
  int x96_joint(const CoreRec& r, int ch, int src, int b, int* conf, int* pr) {
    const int fb = r.nblk;
    S128 es = 0, ex = 0, ec = 0;
    for (int j = 0; j < nsmp9; j++) {
      const S64 xs = xa[src][b][fb + j], xc = xa[ch][b][fb + j];
      es += (S128)xs * xs;
      ex += (S128)xc * xs;
      ec += (S128)xc * xc;
    }
    const int lev = bitlen128((U128)(es / nsmp9)) - 1 - 2 * AQ_F;
    if (es > 0 && ec > 0) {
      const S128 q = shl128(ec, 34) / es;  // (Q34, as the entries' squares)
      int lo = 0, hi = 128;
      while (lo < hi) {
        const int m = (lo + hi + 1) >> 1;
        if ((S128)JOINT_SCALE[m] * JOINT_SCALE[m] <= q) lo = m;
        else hi = m - 1;
      }
      if (lo < 128 && q >= (S128)JOINT_SCALE[lo] * JOINT_SCALE[lo + 1]) lo++;
      *pr = lo;
    }
    if (lev < 0) return -1;
    if (lev < 1 || ex <= 0) return *pr >= 0 ? (*conf = 0, *pr) : -1;
    *conf = imin(lev - 1, 7);
    const S128 g = shl128(ex, 17) / es;  // (Q17)
    int lo = 0, hi = 128;  // (the last entry at most g)
    while (lo < hi) {
      const int m = (lo + hi + 1) >> 1;
      if ((S128)JOINT_SCALE[m] <= g) lo = m;
      else hi = m - 1;
    }
    if (lo < 128 && 2 * g >= (S128)JOINT_SCALE[lo] + JOINT_SCALE[lo + 1]) lo++;
    return lo;
  }

  // X96's quantizer range of ABITS a (its bit allocation less 1) in channel ch
  void x96_range(const CoreRec& r, int ch, int a, S64& lo, S64& hi) const {
    const int how = x96_coding(r, ch, a);
    if (how == 3) {
      hi = (BLOCK_LEVELS[a - 1] - 1) / 2, lo = -hi;
    } else if (how == 2) {
      hi = (1LL << (a - 4)) - 1, lo = -(1LL << (a - 4));
    } else {
      const HuffBook& hb = QB[a - 1][r.x96sel[ch][a - 1]];
      lo = hb.minlev, hi = hb.minlev + hb.nlev - 1;
    }
  }
  // X96's bit allocation search: the ABITS (as coded: 0 none, 1 VQ, 2 up a quantizer's + 1) whose
  // decode channel ch's subband b's values are, a decoded WAV's: FFmpeg's noise where
  // x96_noise_scale() is sure of it, from the generator's state as the ABITS before say (lcg_ab:
  // their subbands without bits drawing where their values aren't all within half a unit of 0; the
  // state's 99.9% of `96-24.dts`'s); else the coarsest lattice of a quantizer (to vhi) at a scale
  // factor p - 3 to p + 5 (the RMS rule's) they all lie on within half a unit, an index of it not 0
  // and its step 1.5 units or more (a finer one fits nearly anything: 763 of `96-24.dts`'s 113529
  // wrong, 5 with it); else VQ, where each 16 of them are the shape entry's at a scale factor within
  // half a unit; -1 where none is, or they're all within half a unit of 0 (`96-24.dts`'s: of its
  // 7694 ABITS that differ from the last ones, 94% right and 2 wrong)
  int x96_ab_search(const CoreRec& r, const X96Sub& s, int ch, int b, int vhi) {
    S64 x[NSMP];
    const int n = x96_values(s, ch, b, x);
    const S128 half2 = (S128)1 << (2 * AQ_F - 2);
    bool zero = true;
    for (int j = 0; j < n && zero; j++) zero = B::jx_near(x[j]);
    if (zero) return -1;
    if (r.x96shuff[ch] != 6 && !s.pmode[ch][b]) {
      int sure = 0;
      x96_noise_scale(lcg_ab, ch, b, &sure);
      if (sure) return 0;
    }
    int near;
    const int p = scale_pred(x, n, SF6, SF6_N, &near);
    int best = -1;
    S64 bss = 0;
    for (int a = 1; a + 1 <= vhi && a <= 26; a++) {
      S64 lo, hi;
      x96_range(r, ch, a, lo, hi);
      for (int i = imax(p - 3, 0); i <= imin(p + 5, SF6_N - 1); i++) {
        const S64 ss = (S64)LOSSY_QUANT[a] * SF6[i];
        if (ss <= bss || ss < (S64)3 << 21) continue;
        QErr q;
        q.set(ss, lo, hi);
        int nz = 0, j = 0;
        for (; j < n; j++)
          if (q.err(x[j], &nz) >= half2) break;
        if (j == n && nz) bss = ss, best = a + 1;
      }
    }
    if (best >= 0) return best;
    bool vq = vhi >= 1;
    for (int pp = 0; pp < (n + 15) / 16 && vq; pp++) {
      const S64* xv = x + 16 * pp;
      const int m = imin(16, n - 16 * pp), qs = hf_shape(xv, m);
      bool ok = false;
      for (int i = 0; i < SF6_N && !ok; i++) {
        ok = true;
        for (int j = 0; j < m && ok; j++) {
          const S64 e = xv[j] - shl64(clip23((HF_VQ[qs][j] * (S64)SF6[i] + 8) >> 4), AQ_F);
          ok = (S128)e * e < half2;
        }
      }
      vq = ok;
    }
    return vq ? 1 : -1;
  }
  // (as ModelSmp's ab_rule(): the search's rule, where it has been right more often than the first
  // guess without it, by a margin (it is rarely wrong); tried in its first 2048 values, while its rule
  // is taken, and in 1 of 64; since format 148, of those first 2048 from the 256th only every 8th
  // where it hasn't been right by 8 and a 64th more often (FATE's X96 samples', right as often as the
  // first guess: 3% faster; `96-24.dts`'s ahead by a third within its first 128))
  bool x96_ab_rule() const { return ab9r[1] > ab9r[0] + 16; }
  bool x96_ab_on() const {
    if (x96_ab_rule()) return true;
    if (ab9_n < 2048) return ab9_n < 256 || ab9r[1] >= ab9r[0] + 8 + ab9r[0] / 64 || !(n_ab9 & 7);
    return !(n_ab9 & 63);
  }

  // The X96 scale factor search (ModelSmp's scale_search()'s): at X96's steps (no adjustment), its
  // quantizer's range; a VQ'd subband's vectors one each pair of subsubframes (16 samples), each the
  // nearest of the two-stage search's at the RMS's scale factor and 2 above and the entry most nearly
  // a multiple of the values at its best scale factor (as the core's), its scale factors to 12 above
  // the RMS's, and where it isn't sure the nearest still (*conf 0: the RMS's is rarely a decoded VQ
  // subband's; `96-24.dts`'s core 3.3% smaller)
  int x96_search(const CoreRec& r, const X96Sub& s, int ch, int b, const S64* v, int n, int p, int* conf) {
    const int ba = s.abits[ch][b], np = (n + 15) / 16;
    S64 lo = 0, hi = 0;
    int vq[2] = {0, 0};
    if (ba >= 2) {
      const int a = ba - 1, how = x96_coding(r, ch, a);
      if (how == 3) {
        hi = (BLOCK_LEVELS[a - 1] - 1) / 2, lo = -hi;
      } else if (how == 2) {
        hi = (1LL << (a - 4)) - 1, lo = -(1LL << (a - 4));
      } else {
        const HuffBook& hb = QB[a - 1][r.x96sel[ch][a - 1]];
        lo = hb.minlev, hi = hb.minlev + hb.nlev - 1;
      }
    } else {
      for (int pp = 0; pp < np && pp < 2; pp++) {
        const S64* x = v + 16 * pp;
        const int m = imin(16, n - 16 * pp);
        S128 bd = -1;
        for (int kk = 0; kk < 2; kk++) {
          const S64 sc = SF6[clip(p + 2 * kk, 0, SF6_N - 1)];
          for (int g = 0; g < 32; g++) cand[g].k = hf_group_dist(g, x, m, sc), cand[g].i = g;
          const int g = select_rank(cand, 32, 0);
          for (int e = 0; e < 32; e++) cand[e].k = hf_dist(g * 32 + e, x, m, sc), cand[e].i = e;
          const int q = g * 32 + select_rank(cand, 32, 0);
          const S128 d = vq_err(x, m, q, sc, bd);
          if (bd < 0 || d < bd) bd = d, vq[pp] = q;
        }
        const int qs = hf_shape(x, m);
        for (int i = imax(p - 3, 0); i <= imin(p + 12, SF6_N - 1); i++) {
          const S128 d = vq_err(x, m, qs, SF6[i], bd);
          if (d < bd) bd = d, vq[pp] = qs;
        }
      }
    }
    S128 e1 = -1, e2 = -1;
    int best = -1;
    for (int i = imax(p - 3, 0); i <= imin(p + (ba >= 2 ? 5 : 12), SF6_N - 1); i++) {
      S128 e = 0;
      if (ba >= 2) {
        e = quant_err(v, n, (S64)LOSSY_QUANT[ba - 1] * SF6[i], lo, hi, e2);  // (past the second least:
      } else {                                                                 // neither of the two then)
        for (int pp = 0; pp < np && pp < 2 && (e2 < 0 || e < e2); pp++)
          e += vq_err(v + 16 * pp, imin(16, n - 16 * pp), vq[pp], SF6[i], e2 < 0 ? -1 : e2 - e);
      }
      if (best < 0 || e < e1) e2 = e1, e1 = e, best = i;
      else if (e2 < 0 || e < e2) e2 = e;
    }
    if (best < 0 || e2 < 0) return -1;
    const S128 eps = (S128)n << (2 * AQ_F - 6);
    const S128 ratio = (e2 + eps) / (e1 + eps);
    if (ratio < 4) return ba < 2 ? (*conf = 0, best) : -1;
    *conf = imin(bitlen128((U128)ratio) - 3, SB_N - 1);
    return best;
  }
  // (as search_on(): kind k's rule, the search's where it is right more often than the better of
  // the others by a 32nd, as ss_rule(); since format 119, by 64 more and an 8th before: `96-24.dts`'s
  // core 118 bytes smaller, FATE's x96_51 sample's 39; by 16 and a 32nd, 46 bytes more of them).
  // Since format 149 counted where the search found one, as ss_rule()
  bool x96_rule(int k) const {
    const U32 lead = imax(sfq9[k][0], sfq9[k][1]);
    return sfq9[k][2] > lead + lead / 32;
  }
  bool x96_search_on(int k) const { return ss9_n < 2048 || x96_rule(k) || !(n_sf9 & 63); }

  // The entry whose noise, from the generator's state st (xor 1), lies nearest channel ch's subband
  // b's values in the subframe (*sure: where its distance is under a unit a value and a quarter of
  // the next's); of entries the same (1 and 2, 3 and 4), the first, as the encoders take them
  // (`96-24.dts`'s X96 scale factors 99.4% the audio's from 94.5%, its core 1.5% smaller)
  int x96_noise_scale(U32 st, int ch, int b, int* sure) const {
    S32 rv[NSMP];
    st ^= 1;
    for (int j = 0; j < nsmp9; j++) rv[j] = lcg_next(st);
    int bi = -1;
    S128 be = 0, e2 = -1;
    for (int i = 0; i < SF6_N; i++) {
      if (i > 0 && SF6[i] == SF6[i - 1]) continue;
      S128 e = 0;
      for (int j = 0; j < nsmp9; j++) {
        const S64 y = SF6[i] > 1 ? ((S64)rv[j] * (S32)SF6[i] + ((S64)1 << 30)) >> 31 : 0;  // (FFmpeg's mul31())
        const S64 d = X9[ch][b][j] - shl64(y, AQ_F);
        e += (S128)d * d;
      }
      if (bi < 0 || e < be) e2 = bi < 0 ? -1 : be, be = e, bi = i;
      else if (e2 < 0 || e < e2) e2 = e;
    }
    *sure = be < (S128)nsmp9 << (2 * AQ_F) && (e2 < 0 || 4 * be < e2);
    return bi;
  }
  // Channel ch's subband b's scale factor v (0-63): against the one the audio makes, where the
  // channel is bound, else the last. By the subband's kind (k: its bits, its VQ, neither) the rules,
  // the one that has been right more often: the RMS rule (as the core's); the kind's own, a decoded
  // WAV's (where the subband has no bits, 2.1 times the peak: the decoder's noise is uniform to half
  // the scale factor; VQ'd, 1.4 times the RMS); the scale factor search (x96_search(): a decoded
  // WAV's too, where the subband has bits or a VQ vector; where it isn't sure, the rule before's);
  // and where the subband has no bits, FFmpeg's noise (x96_noise_scale(), where it is sure), where
  // that has been right more often than the rest, by a margin (`96-24.dts`'s core 3.7% smaller).
  // Then the noise's draws, where the subband has no bits and the scale factor is above 1
  S64 x96_scale(const CoreRec& r, const X96Sub& s, int ch, int b, S64 v) {
    v = x96_scale0(r, s, ch, b, v);
    if (s.abits[ch][b] == 0 && (r.x96shuff[ch] == 6 ? SF7[v & 127] : SF6[v & 63]) > 1) {  // (the noise's draws)
      U32 st = lcg_run ^ 1;
      for (int j = 0; j < nsmp9; j++) lcg_next(st);
      lcg_run = st ^ 1;
    }
    return v;
  }
  S64 x96_scale0(const CoreRec& r, const X96Sub& s, int ch, int b, S64 v) {
    const int ba = s.abits[ch][b], k = ba >= 2 ? 0 : ba == 1 ? 1 : 2;
    M_scl_v D;
    D.pl = 15;
    int p = -1, p0 = -1, p1 = -1, ps = -1, pq = -1, conf = 0, tried = 0, near = SB_N - 1;
    if (bd9[ch]) {
      S64 x[NSMP];
      const int n = x96_values(s, ch, b, x);
      if (n) {
        p0 = p = scale_pred(x, n, SF6, SF6_N, &near);
        if (k == 1) {
          for (int i = 0; i < n; i++) x[i] = x[i] * 7 / 5;
          int nr;
          p1 = scale_pred(x, n, SF6, SF6_N, &nr);
        } else if (k == 2) {
          S64 pk = 0;
          for (int i = 0; i < n; i++) pk = imax(pk, x[i] < 0 ? -x[i] : x[i]);
          p1 = scale_near(pk * 21 / 10, SF6, SF6_N);
        }
        if (p1 >= 0 && sfr9[k][1] + 64 >= sfr9[k][0]) p = p1, near = SB_N - 1;
        if (k < 2 && x96_search_on(k)) {
          S64 y[NSMP];
          x96_values(s, ch, b, y);
          ps = x96_search(r, s, ch, b, y, n, p0, &conf), tried = 1;
        }
        pq = ps >= 0 ? ps : p;
        if (tried && x96_rule(k)) {
          p = pq;
          if (ps >= 0) near = conf;
        }
      }
    }
    int pl = -1, sure = 0;
    if (bd9[ch] && k == 2 && r.x96shuff[ch] != 6) {
      pl = x96_noise_scale(lcg_run, ch, b, &sure);
      if (!sure) pl = -1;
    }
    const int pr = p;
    if (pl >= 0 && B::jx_more(lcg_r, 4, 1)) p = pl, near = SB_N - 1;
    const S32 A = hsc[ch][b], P = hps[ch][b];
    D.dp = p >= 0 ? sf_run(SF6, SF6_N, p) : 0;
    D.kd = ba >= 2 ? 0 : 2;
    D.ab = ba >= 2 ? vvar(ba, 27) : 0;
    D.pm = s.pmode[ch][b];
    D.pk = p >= 0;
    D.pn = near;
    D.lp = A && P ? dvar(A - P) : 9;
    D.hm = hm9[ch];
    D.bd = b;
    D.cc = chan_class(ch);
    D.nb = 9;
    D.gq = D.bq = 0;
    v = bd9[ch] ? this->scale(D, v, p, A, 64) : x96_sfit(r, s, ch, b, k, ba, D, v, A);
    if (p >= 0) {
      hm9[ch] = v == p ? 1 : 2;
      n_sfhit9 += v == p;
    }
    if (pl >= 0) B::jx_tally(lcg_r, v, pr >= 0 ? pr : A - 1, pl);
    psc9[ch][b] = p + 1;
    n_sf9++;
    if (p0 >= 0) {
      sfr9[k][0] += v == p0, sfr9[k][1] += p1 >= 0 && v == p1;
      if (tried) {
        if (ps >= 0) {
          sfq9[k][0] += v == p0, sfq9[k][1] += p1 >= 0 && v == p1, sfq9[k][2] += v == pq;
          if (sfq9[k][0] + sfq9[k][1] + sfq9[k][2] >= 1u << 16) sfq9[k][0] >>= 1, sfq9[k][1] >>= 1, sfq9[k][2] >>= 1;
        }
        ss9_n += ss9_n < 2048;
      }
      if (sfr9[k][0] + sfr9[k][1] >= 1u << 16) sfr9[k][0] >>= 1, sfr9[k][1] >>= 1;
    }
    return v;
  }

  // Since format 251 channel ch's HF VQ index v (unbound) of subband b's pair of subsubframes p, as the core's
  // code_hfvq_nw(): where the subband has a last one, sid's flag (sdd's where dw_rule()) of whether that one, as
  // side_index()'s; else by the mixture over the code book's entries, that one left out, of the count trees (hv9_*)
  // and the guesses' entries near each by the core's kernels at HV_B0 and HV_B1 (hv_row() of the first 16 values,
  // ni 1): the vectors of the channel before and the one before it at the subband and pair, the subband's last one,
  // the subframe's pair before, the subband below's at the pair, the subband above's last one; its 10 bits each by
  // the masses of its node's two halves, then the weights (each a step HV_ETA toward its share of the index's
  // probability, at least HV_WMIN, the guesses' there and the counts'; all then normalized), from the counts' 0.35
  // each and the guesses' 0.075 each, and the counts. Without their WAVs the X96 piece 67 bytes smaller, `96-24.dtsc`
  // 276, FATE's X96 samples 73 each. Against it: the kernels by the first 32 values, 8 and 11 bytes bigger (FATE's
  // samples 4 smaller each); the earlier channels' guesses alone, 1 and 6 smaller (FATE's 8 and 9 bigger), the others
  // alone, 24 and 25 bigger (FATE's 17 each); no count by the scale factor's 0, 2 and 8 bigger (FATE's 8 and 9); the
  // steps toward the shares 1/32, 5 and 6 bigger (FATE's 16 each); the flag against the pair before, the same (README)
  template <class V, class F>
  bool hv9_flag(F& f, int ch, int b, S64 v, S32 A) {
    V D;
    D.fld = SF_HFVQ, D.cc = chan_class(ch), D.bd = b, D.lv = vvar(A, kVal), D.pq = 0, D.st = this->sst;
    D.ac = 8, D.ab = 0, D.ec = 9, D.tr = 0, D.sa = D.sb = D.sp = D.sk = 0;
    B::sel(f, D);
    return f.bit(SN_SAME, ENC && v == A - 1);
  }
  void hv9_make(int ch, int b) {
    if (!hv9_z0) B::hv_tree0(hv9_t0), B::hv_tree0(hv9_tq[0]), B::hv_tree0(hv9_tq[1]), hv9_z0 = 1;
    if (!hv9_bz[b]) B::hv_tree0(hv9_tb[b]), hv9_bz[b] = 1;
    if (!hv9_cz[ch][b]) B::hv_tree0(hv9_tc[ch][b]), hv9_cz[ch][b] = 1;
    if (!hv9_wz[ch]) {
      for (int m = 0; m < (1 << HV9_G); m++) {
        double w[HV9_K], t = 0.0;
        w[0] = w[1] = w[2] = w[3] = 0.35;
        for (int g = 0; g < HV9_G; g++) w[4 + 2 * g] = w[5 + 2 * g] = (m >> g & 1) ? 0.075 : 0.0;
        for (int i = 0; i < HV9_K; i++) t += w[i];
        for (int i = 0; i < HV9_K; i++) hv9_w[ch][m][i] = w[i] / t;
      }
      hv9_wz[ch] = 1;
    }
  }
  void hv9_add(int ch, int b, int z, int u) {
    B::hv_add(hv9_t0, u), B::hv_add(hv9_tb[b], u), B::hv_add(hv9_tc[ch][b], u), B::hv_add(hv9_tq[z], u);
  }
  S64 x96_hfvq_nw(const CoreRec& r, const X96Sub& s, int ch, int b, int p, S64 v) {
    static constexpr int N = B::HV_N;
    const S32 A = hvq[ch][b];
    const int z = s.scale[ch][b] == 0;
    hv9_make(ch, b);
    int pv = -1;  // (the last one, left out)
    if (A) {
      const bool same =
          this->dw_rule() ? hv9_flag<M_sdd_v>(this->f_sdd, ch, b, v, A) : hv9_flag<M_sid_v>(this->f_sid, ch, b, v, A);
      if (same) {
        this->sst = 1;
        hv9_add(ch, b, z, (A - 1) & (N - 1));
        return A - 1;
      }
      pv = (A - 1) & (N - 1);
    }
    this->sst = A ? 2 : 0;
    const double* g[HV9_K] = {};
    int m = 0;
    auto put = [&](int k, int u) {
      const auto* h = this->hv_row(u & (N - 1), 1);
      g[4 + 2 * k] = h->c[0], g[5 + 2 * k] = h->c[1], m |= 1 << k;
    };
    const int b0 = r.x96start;
    for (int k = 0; k < 2; k++) {
      const int e = ch - 1 - k;
      if (e >= 0 && b >= b0 && b < r.x96nsubs[e] && s.abits[e][b] == 1) put(k, s.vq[e][b][p]);
    }
    if (hvq[ch][b]) put(2, hvq[ch][b] - 1);
    if (p > 0) put(3, s.vq[ch][b][p - 1]);
    if (b - 1 >= b0 && s.abits[ch][b - 1] == 1) put(4, s.vq[ch][b - 1][p]);
    if (b + 1 < NB && hvq[ch][b + 1]) put(5, hvq[ch][b + 1] - 1);
    double* const w = hv9_w[ch][m];
    const U32 *const k0 = hv9_t0, *const kb = hv9_tb[b], *const kc = hv9_tc[ch][b], *const kq = hv9_tq[z];
    const double i0 = 1.0 / (double)k0[1], ib = 1.0 / (double)kb[1], ic = 1.0 / (double)kc[1], iq = 1.0 / (double)kq[1];
    auto cm = [&](int n) {
      return w[0] * (double)k0[n] * i0 + w[1] * (double)kb[n] * ib + w[2] * (double)kc[n] * ic +
             w[3] * (double)kq[n] * iq;
    };
    int node = 1, lo = 0, f = 1;
    for (int d = B::HV_BITS - 1; d >= 0; d--) {
      const int h = 1 << d;
      double L = cm(2 * node), R = cm(2 * node + 1);
      for (int k = 4; k < HV9_K; k++)
        if (g[k]) L += w[k] * (g[k][lo + h] - g[k][lo]), R += w[k] * (g[k][lo + 2 * h] - g[k][lo + h]);
      if (pv >= lo && pv < lo + 2 * h) {
        double M = cm(N + pv);
        for (int k = 4; k < HV9_K; k++)
          if (g[k]) M += w[k] * (g[k][pv + 1] - g[k][pv]);
        (pv < lo + h ? L : R) -= M;
        L = L < 0.0 ? 0.0 : L, R = R < 0.0 ? 0.0 : R;
      }
      if (!(L + R > 0.0)) L = R = 1.0;
      U32 q = (U32)(L / (L + R) * (double)CO_ONE + 0.5);
      q = q < 1 ? 1 : q > CO_ONE - 1 ? CO_ONE - 1 : q;
      const int bit = this->hv_bit(q, B::HV_BITS + d, z, f, ENC && ((v >> d) & 1));
      node = 2 * node + bit, lo += bit * h;
    }
    double P[HV9_K] = {(double)k0[N + lo] * i0, (double)kb[N + lo] * ib, (double)kc[N + lo] * ic,
                       (double)kq[N + lo] * iq},
           T = 0.0;
    for (int k = 4; k < HV9_K; k++)
      if (g[k]) P[k] = g[k][lo + 1] - g[k][lo];
    for (int k = 0; k < HV9_K; k++) T += w[k] * P[k];
    if (T > 0.0) {
      double sum = 0.0;
      for (int k = 0; k < HV9_K; k++) {
        if (k >= 4 && !g[k]) continue;
        w[k] += B::HV_ETA * (w[k] * P[k] / T - w[k]);
        w[k] = w[k] < B::HV_WMIN ? B::HV_WMIN : w[k];
        sum += w[k];
      }
      for (int k = 0; k < HV9_K; k++) w[k] /= sum;
    }
    hv9_add(ch, b, z, lo);
    return lo;
  }
  // Since format 251 channel ch's ADPCM predictor v (unbound) of subband b, as the core's code_pvq_nw(): against the
  // LPC of the subband's last NW_NY decoded values (py9), moved toward the last predictor's coefficients and those of
  // the channel before's and the one before it at the subband (where they predict there), the 64 blocks and then the
  // block's 64 entries by code_cand()'s ranks, keyed by the distance from it and the prediction error on those values;
  // the three first by how often each has been the predictor in the channel (pvt9). Without their WAVs (beside
  // x96_hfvq_nw()'s) the X96 piece 54 bytes smaller, `96-24.dtsc` 109, FATE's X96 samples the same (alone 47 and 97
  // smaller, FATE's 2 bigger each); the ring kept through an inactive subband, the same (README)
  int x96_pvq_nw(const CoreRec& r, const X96Sub& s, int ch, int b, int v) {
    S32 y[B::NW_NY];
    for (int k = 0; k < B::NW_NY; k++) y[k] = py9[ch][b][(pyp9[ch][b] + k) & (B::NW_NY - 1)];
    S128 rr[5];
    B::nw_lpc_r(y, rr);
    S64 al[4];
    int g = 0, g4 = 0;
    lpc4_solve(rr, al, &g, &g4);
    auto pr = [&](int e) {
      return e >= 0 && b >= r.x96start && b < r.x96nsubs[e] && s.pmode[e][b] ? (int)s.pvq[e][b] : -1;
    };
    double pc[5][5];
    const bool ce = B::pv_corr_y(y, pc);
    return this->code_pvq_nw_c(al, hpv[ch][b] - 1, pr(ch - 1), pr(ch - 2), v, ch, b, g, lrank9[ch][b][VK_PVQ],
                               lrank9[ch][b][VK_PVE], pc, ce, pvt9[ch]);
  }

  // (since format 250) channel ch's subband b's scale factor v (its kind k, its ABITS ba) where the WAV doesn't bind
  // the channel: by the logistic about its kind's fit's value mu (scale_val_n(), scn's, as the core's first ones
  // are), of scale SF9_SC / 2 ln 2 times the fit's residuals' mean magnitude where the subband below lay as far from
  // the fit's value (rounded 0, 1, 2, more, or no subband below), the fit's value rounded the first guess where it has
  // been right more often than the last, by SF9_TA and a fourth; the channel before's move at the subband the context
  // pn, as the core's, and the subband below's distance from mu, rounded, nb. The fit's regressors: the last, the
  // subband below's now and last, the channel before's now, the one above's last, the last but one, the channel
  // before's below and above now and its last, the subband two below's now (each with whether it is there), the
  // subband's place, the ABITS (where it has bits) and 1; its sums forgotten by SF9_LAM a scale factor, ridged by
  // SF9_RID, solved at each of its first 256 and every 16th after. Without their WAVs `96-24.dtsc` 4124 bytes smaller,
  // its piece 1673, FATE's X96 samples 159 each (README)
  S64 x96_sfit(const CoreRec& r, const X96Sub& s, int ch, int b, int k, int ba, M_scl_v& D, S64 v, S32 A) {
    const int b0 = r.x96start;
    const bool cb = ch > 0 && b < r.x96nsubs[ch - 1];
    double x[SF9_N];
    auto put = [&](int i, S32 h) { x[i] = h ? (double)(h - 1) : 0.0, x[SF9_V + i] = h ? 1.0 : 0.0; };
    put(0, hsc[ch][b]);
    put(1, b > b0 ? s.scale[ch][b - 1] + 1 : 0);
    put(2, b > 0 ? hsc[ch][b - 1] : 0);
    put(3, cb ? s.scale[ch - 1][b] + 1 : 0);
    put(4, b + 1 < NB ? hsc[ch][b + 1] : 0);
    put(5, hsc2[ch][b]);
    put(6, ch > 0 && b > b0 && b - 1 < r.x96nsubs[ch - 1] ? s.scale[ch - 1][b - 1] + 1 : 0);
    put(7, ch > 0 && b + 1 < r.x96nsubs[ch - 1] ? s.scale[ch - 1][b + 1] + 1 : 0);
    put(8, cb ? hsc[ch - 1][b] : 0);
    put(9, b - 1 > b0 ? s.scale[ch][b - 2] + 1 : 0);
    x[2 * SF9_V] = (double)(b - 32) * (1.0 / 16.0);
    x[2 * SF9_V + 1] = k == 0 ? (double)(ba - 8) * (1.0 / 8.0) : 0.0;
    x[2 * SF9_V + 2] = 1.0;
    double mu = 0.0;
    for (int i = 0; i < SF9_N; i++) mu += sf9_w[k][i] * x[i];
    mu = mu < 0.0 ? 0.0 : mu > 63.0 ? 63.0 : mu;
    const bool hb = x[SF9_V + 1] > 0.0;
    const double db = hb ? x[1] - mu : 0.0, adb = db < 0.0 ? -db : db;
    const int cl = hb ? (adb < 0.5 ? 0 : adb < 1.5 ? 1 : adb < 2.5 ? 2 : 3) : 4;
    double sg = SF9_SC * (sf9_nc[k][cl] >= 16 ? sf9_mc[k][cl] : sf9_n[k] ? sf9_m[k] : 1.0) * 0.72134752044448170;  // (1 / 2 ln 2)
    sg = sg < 0.1 ? 0.1 : sg;
    const int pfit = (int)floor(mu + 0.5);
    const int pf = sf9_t[k][1] > sf9_t[k][0] + SF9_TA + (sf9_t[k][0] >> 2) ? pfit : -1;
    if (cb && hsc[ch - 1][b]) {
      const int d = s.scale[ch - 1][b] - (hsc[ch - 1][b] - 1);
      D.pn = d <= -2 ? 0 : d == -1 ? 2 : d == 0 ? 4 : d == 1 ? 5 : 6;
    }
    D.nb = hb ? (int)clip((S64)floor(db + 0.5), -4, 4) + 4 : 9;
    v = this->scale(D, v, pf, A, 64, 0, 0, nullptr, nullptr, 0, true, mu, 1.0 / sg);
    sf9_t[k][0] += A && v == A - 1, sf9_t[k][1] += v == pfit;
    if (sf9_t[k][0] + sf9_t[k][1] >= 1u << 16) sf9_t[k][0] >>= 1, sf9_t[k][1] >>= 1;
    const double e = (double)v - mu, ae = e < 0.0 ? -e : e;
    sf9_m[k] = sf9_n[k] ? sf9_m[k] + (ae - sf9_m[k]) * (1.0 / 64.0) : ae;
    sf9_mc[k][cl] = sf9_nc[k][cl] ? sf9_mc[k][cl] + (ae - sf9_mc[k][cl]) * (1.0 / 64.0) : ae;
    sf9_nc[k][cl] += sf9_nc[k][cl] < 1000000;
    double* const R = sf9_r[k];
    for (int i = 0; i < SF9_N; i++) {
      for (int j = 0; j <= i; j++) R[i * SF9_N + j] = SF9_LAM * R[i * SF9_N + j] + x[i] * x[j];
      sf9_c[k][i] = SF9_LAM * sf9_c[k][i] + x[i] * (double)v;
    }
    if (++sf9_n[k] < 256 || !(sf9_n[k] & 15)) sf9_solve(k);
    return v;
  }
  // (the fit of kind k solved: its sums ridged by SF9_RID, by Cholesky's factors; its weights kept where they aren't
  // positive definite)
  void sf9_solve(int k) {
    double L[SF9_N * SF9_N], y[SF9_N], w[SF9_N];
    const double* const R = sf9_r[k];
    for (int i = 0; i < SF9_N; i++)
      for (int j = 0; j <= i; j++) {
        double a = R[i * SF9_N + j] + (i == j ? SF9_RID : 0.0);
        for (int q = 0; q < j; q++) a -= L[i * SF9_N + q] * L[j * SF9_N + q];
        if (i == j) {
          if (!(a > 1e-12)) return;
          L[i * SF9_N + i] = sqrt(a);
        } else
          L[i * SF9_N + j] = a / L[j * SF9_N + j];
      }
    for (int i = 0; i < SF9_N; i++) {
      double a = sf9_c[k][i];
      for (int q = 0; q < i; q++) a -= L[i * SF9_N + q] * y[q];
      y[i] = a / L[i * SF9_N + i];
    }
    for (int i = SF9_N - 1; i >= 0; i--) {
      double a = y[i];
      for (int q = i + 1; q < SF9_N; q++) a -= L[q * SF9_N + i] * w[q];
      w[i] = a / L[i * SF9_N + i];
    }
    for (int i = 0; i < SF9_N; i++) sf9_w[k][i] = w[i];
  }

  // Since format 251 the index v (in lo..hi) of sample j of an unbound channel ch's subband b below 32 (the core's,
  // whose residual X96 codes there), of ABITS RQ9_AX at most (as coded) and lo..hi at most 17 indexes, by counts in
  // the context of the ABITS, the core's index at the sample (0, 1 or more in size: its sign taken out of v; or none,
  // where the core codes the subband by VQ, without bits or not at all) and the core's step at the sample against
  // X96's, in quarters of doublings (lg16()'s): whether v is 0, its sign, whether its size is past 1, 2 and 3 on, the
  // sizes' counts by its sign, each decision by its odds so far, (2 n0 + 1) / (2 n + 2). X96's residual is the
  // audio's offset within the core's cell, so the core's index says which way it lies: where neither is 0, against
  // the core's sign 65% of the time (the audio's values thinning out away from 0, more of the cell's lie on its side
  // nearer 0); where the core's step is under about 5/4 of X96's, mostly in the core's top two subbands, which its
  // decimation to 48 kHz attenuated (X96's residual there 0.4 and 11 times the core's value), with it. Without their
  // WAVs the X96 piece 1476 bytes smaller (its X96 indexes in the core's subbands 6.3%), `96-24.dtsc` 3545 (6.4%),
  // FATE's X96 samples 5 each. Against it (from the steps in half doublings: the piece 1463 smaller, `96-24.dtsc`
  // 3470): those in quarters, 13 and 75 smaller (FATE's samples 1 bigger each); ABITS 3 at most, 23 and 55 bigger
  // (FATE's 4 each); 6 at most (in quarters), 1 bigger and the same; one set of the sizes' counts for both signs, 13
  // and 35 bigger; the counts halved at 1024, 3 and 11 bigger, at 16384 1 smaller each. By an offline model of the
  // piece's: contexts of the subband (27-29, 30 or 31) too, 3 bytes smaller, of the last index's size, 59 bigger, of
  // the core's PMODE, 8 bigger; mixtures of such models, 42-91 bigger. And the core's step as a regressor of the
  // scale factors' fit (x96_sfit()), 2 bytes smaller on the piece, 1 bigger on `96-24.dtsc` (README)
  S64 x96_qr(const CoreRec& r, int sf, const X96Sub& s, int ch, int b, int j, S64 v, S64 lo, S64 hi) {
    const CoreSub& cs = r.sub[sf];
    int kz = 3, kr = 0, sg = 1;
    if (b < r.nsubs[ch] && b < r.nvqsub[ch] && cs.abits[ch][b] > 0) {
      const S32 q = cs.q[ch][b][j];
      const S64 css = step_scale(r, cs, ch, b, j >> 3), xss = x96_ss(s, ch, b);
      kz = q == 0 ? 0 : (q == 1 || q == -1) ? 1 : 2;
      sg = q < 0 ? -1 : 1;
      if (css > 0 && xss > 0) {
        kr = ((lg16((U64)css) - lg16((U64)xss)) >> 2) + RQ9_NR / 2;
        kr = kr < 0 ? 0 : kr > RQ9_NR - 1 ? RQ9_NR - 1 : kr;
      }
    }
    U16(*const cn)[2] = rq9_n[s.abits[ch][b] - 2][kz][kr];
    auto bit = [&](int k, int x) {
      U16* const n = cn[k];
      U32 p = (U32)((U64)(2 * n[0] + 1) * CO_ONE / (2 * ((U64)n[0] + n[1]) + 2));
      p = p < 1 ? 1 : p > CO_ONE - 1 ? CO_ONE - 1 : p;
      const int y = c->code_bit(p, x);
      if (++n[y] >= RQ9_LIM) n[0] >>= 1, n[1] >>= 1;
      return y;
    };
    // (in v's sign as the core's: u, within vlo..vhi)
    const S64 vlo = sg > 0 ? lo : -hi, vhi = sg > 0 ? hi : -lo, u = ENC ? sg * v : 0, au = u < 0 ? -u : u;
    bool nz;
    if (vlo > 0 || vhi < 0) nz = true;
    else if (vlo == 0 && vhi == 0) nz = false;
    else nz = bit(0, ENC && u != 0);
    S64 w = 0;
    if (nz) {
      int neg;
      if (vhi < 1) neg = 1;
      else if (vlo > -1) neg = 0;
      else neg = bit(1, ENC && u < 0);
      const S64 mx = neg ? -vlo : vhi;
      S64 m = 1;
      while (m < mx && bit(2 + 3 * neg + (int)(m - 1 < 2 ? m - 1 : 2), ENC && au > m)) m++;
      w = neg ? -m : m;
    }
    return sg * w;
  }
  // sample j of channel ch's subband b (its index v in lo..hi): as ModelSmp's code_q(), at X96's
  // step and scale (since format 251 an unbound channel's below 32 by x96_qr()); then the decoder's sample, for the
  // ADPCM predictions after it
  S64 x96_q(const CoreRec& r, int sf, const X96Sub& s, int ch, int b, int j, S64 v, S64 lo, S64 hi) {
    const int a = s.abits[ch][b] - 1, pm = s.pmode[ch][b], bd = bd9[ch] && !B::past_end(B::tframe + fb9 + j);
    const S64 ss = x96_ss(s, ch, b);
    const S32 pred = pm ? adpcm_pred(s.pvq[ch][b], yh9[ch][b]) : 0;
    S64 qp = 0, alt = 0;
    S128 dist = 0;
    if (bd) qp = requant(X9[ch][b][j] - shl64(pred, AQ_F), ss, lo, hi, &dist, &alt);
    M_smp_v D;
    D.ab = a;
    D.hw = x96_coding(r, ch, a);
    D.pk = bd;
    D.nr = bd ? near_bucket(dist, (S128)ss << AQ_F, 17) : 0;
    const S128 lvu = (S128)SF6[imax(esmax9[ch] - 1, 0)] << 38;
    D.nl = bd ? near_bucket(dist, lvu, 28) : 0;
    D.ql = bd ? imin(bit_len((U64)(qp < 0 ? -qp : qp)), 21) : 0;
    D.hm = imin(__builtin_popcount(miss9[ch][b]), 3);
    D.pm = pm;
    D.bd = b;
    D.m1 = q1_9[ch][b] ? imin(q1_9[ch][b] - 1, 21) : 22;
    D.m2 = q2_9[ch][b] ? imin(q2_9[ch][b] - 1, 21) : 22;
    D.sq = bd ? svar(qp) : 0;
    D.s1 = qs9[ch][b];
    int how = 2;
    if (!bd && b < NSUB && s.abits[ch][b] <= RQ9_AX && hi - lo <= 16) v = x96_qr(r, sf, s, ch, b, j, v, lo, hi);
    else v = code_index(D, v, bd, qp, alt, lo, hi, &how, &B::hcal[NSUB + b], dist, lvu, 0, bd ? (S128)ss << AQ_F : 0);
    miss9[ch][b] = (U8)(miss9[ch][b] << 1 | (bd && how != 0));
    n_smp9++;
    n_hit9 += bd && how == 0;
    q2_9[ch][b] = q1_9[ch][b];
    q1_9[ch][b] = 1 + bit_len((U64)(v < 0 ? -v : v));
    qs9[ch][b] = (S8)svar(v);
    push9(ch, b, clip23((S64)dequantize((S32)v, ss) + pred));
    return v;
  }
  INLINE void push9(int ch, int b, S32 y) {
    S32* h = yh9[ch][b];
    h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = y;
    py9[ch][b][pyp9[ch][b]] = y, pyp9[ch][b] = (U8)((pyp9[ch][b] + 1) & (B::NW_NY - 1));
  }

  // the subframe done: the decoder's samples of its subbands without indexes (a VQ'd one's vectors,
  // none of one without bits: its noise isn't the model's), the predictions added; the audio's last
  // samples; its values as the last ones
  void x96_subframe_end(const CoreRec& r, int sf) {
    const X96Sub& s = r.xs[sf];
    lcg_ = lcg_run;
    if (B::x96a) {  // (X96's steps against the core's where it codes the core's subbands too: jx_search())
      B::jx_lo = r.x96start;
      for (int ch = 0; ch < r.npchs; ch++)
        for (int b = r.x96start; b < r.x96nsubs[ch] && b < NSUB; b++) {
          B::jx_wv[ch][b] = s.abits[ch][b] == 1;
          const S64 cs = B::jx_cs[sf][ch][b];
          if (cs <= 0) continue;
          if (s.abits[ch][b] >= 2) B::jx_count(B::jx_h[b], B::jx_hn[b], lg16((U64)x96_ss(s, ch, b)) - lg16((U64)cs) + 128, B::jx_hb[b]);
          else if (s.abits[ch][b] == 1)
            B::jx_count(B::jx_hv[b], B::jx_hvn[b], lg16((U64)SF6[s.scale[ch][b] & 63] << 22) - lg16((U64)cs) + 128);
        }
    }
    for (int ch = 0; ch < r.npchs; ch++)
      for (int b = 0; b < NB; b++) {
        const int in = b >= r.x96start && b < r.x96nsubs[ch], ba = in ? s.abits[ch][b] : 0;
        hsc2[ch][b] = hsc[ch][b];
        if (!in) {  // (FFmpeg's: an inactive subband's history cleared)
          yh9[ch][b][0] = yh9[ch][b][1] = yh9[ch][b][2] = yh9[ch][b][3] = 0;
          for (int k = 0; k < B::NW_NY; k++) py9[ch][b][k] = 0;
          hpm[ch][b] = hab[ch][b] = hsc[ch][b] = hps[ch][b] = hen[ch][b] = 0;
        } else {
          if (ba < 2) {
            for (int j = 0; j < nsmp9; j++) {
              S64 y = 0;
              if (ba == 1) y = clip23((HF_VQ[s.vq[ch][b][j >> 4]][j & 15] * (S64)SF6[s.scale[ch][b] & 63] + 8) >> 4);
              if (s.pmode[ch][b]) y = clip23(y + adpcm_pred(s.pvq[ch][b], yh9[ch][b]));
              push9(ch, b, (S32)y);
            }
            q1_9[ch][b] = q2_9[ch][b] = 0, qs9[ch][b] = 0;
          }
          hpm[ch][b] = s.pmode[ch][b] + 1;
          if (s.pmode[ch][b]) hpv[ch][b] = s.pvq[ch][b] + 1;
          hab[ch][b] = ba + 1;
          hsc[ch][b] = s.scale[ch][b] + 1;
          hps[ch][b] = psc9[ch][b];
          if (ba == 1) hvq[ch][b] = s.vq[ch][b][0] + 1;
          hen[ch][b] = bd9[ch] ? eab9[ch][b] : 0;
        }
        const int src = r.x96joinx[ch] - 1;
        if (src >= 0 && b >= r.x96nsubs[ch] && b < r.x96nsubs[src]) {
          hjs[ch][b] = s.jscale[ch][b] + 129;
          jem[ch][b] += (256 * s.jscale[ch][b] - jem[ch][b]) >> 3;
        }
        psc9[ch][b] = 0;
        if (bd9[ch] && in)
          for (int k = 0; k < 4; k++) xh9[ch][b][k] = X9[ch][b][nsmp9 - 1 - k];
      }
  }
};
