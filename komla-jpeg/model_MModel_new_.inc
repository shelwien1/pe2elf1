// model: MModel::new_, included in the body of struct MModel (model_MModel.inc).

static MModel new_(const Frame& f, Slice<Pair<usize, usize> > rows, Slice<Pair<bool, bool> > coded) {
  const Tables& t = tables();
  usize total = 0;
  for( usize i = 0; i<min<usize>(rows.size(), f.comps.size()); i++ ) {
    total += (rows[i].second-rows[i].first)*f.comps[i].pw;
  }
  u32 cap = clamp<u32>(64u-lz64((u64)max<usize>(total, 1)), 12, 16);
  const Arr<u32, 16> lb = {14u, 16, 16, 16, 16, 16, 16, 16, 20, 20, 10, 16, 16, 18, 16, 16};
  Arr<CtxTable, 16> tabs;
  for( usize i = 0; i<lb.size(); i++ ) {
    tabs[i] = CtxTable::with_init(min<u32>(lb[i], cap), SLOT_BITS, CTR_LIMIT, CTR_INIT|1);
  }
  Arr<CtxTable, 5> nzt;
  for( usize i = 0; i<5; i++ ) {
    nzt[i] = CtxTable::with_init(min<u32>(12, cap), 6, CTR_LIMIT, CTR_INIT|1);
  }
  const Comp& l0 = f.comps[0];
  Vec<Plane> planes;
  for( usize i = 0; i<f.comps.size(); i++ ) {
    const Comp& c = f.comps[i];
    usize h = rows[i].second-rows[i].first;
    usize n = c.pw*h;
    Arr<i32, 64> q{};
    for( usize k = 0; k<64; k++ ) {
      q[k] = (i32)max<u16>(c.q[k], 1);
    }
    bool dc_c = coded[i].first;
    bool ac_c = coded[i].second;
    planes.push_back(Plane{
      .w = c.pw,
      .h = h,
      .q = q,
      .luma = i==0,
      .sx = max<usize>(l0.h/c.h, 1),
      .sy = max<usize>(l0.v/c.v, 1),
      .nz77 = Vec<u8>(n, 0),
      .nze = Vec<u8>(n, 0),
      .border = Vec<Arr<i16, 32> >(n, Arr<i16, 32>{}),
      .dcres = Vec<i16>(n, 0),
      .eerr = Vec<Arr<u8, 14> >(n, Arr<u8, 14>{}),
      .mask = Vec<u64>(n, 0),
      .act = Vec<u16>(n, 0),
      .pix = i==0&&f.comps.size()>1 ? Vec<Arr<i16, 64> >(n, Arr<i16, 64>{}) : Vec<Arr<i16, 64> >{},
      .cfl = i>0 ? Vec<Arr<i64, 4> >(n, Arr<i64, 4>{}) : Vec<Arr<i64, 4> >{},
      .dc_coded = dc_c,
      .ac_coded = ac_c,
      .dc_w = c.pw,
      .dc_h = h,
      .ac_w = c.pw,
      .ac_h = h,
    });
  }
  SliceMut<u32> lap = model_vec<u32>(4096);
  for( usize i = 0; i<4096; i++ ) {
    lap[i] = (u32)round(kj::exp(-(f64)i/256.0)*65536.0);
  }
  SliceMut<Feats> ls_feats_v = model_vec<Feats>(2*49);
  SliceMut<Ols> ls_v = model_vec<Ols>(2*49);
  for( usize i = 0; i<2*49; i++ ) {
    ls_feats_v[i] = kj::ls_feats(i/49, i%49);
    ls_v[i] = Ols::new_(ls_feats_v[i].size(), 1.0-1.0/LS_WINDOW, LS_RIDGE, LS_INTERVAL);
  }
  SliceMut<Feats> els_feats_v = model_vec<Feats>(2*2*8);
  SliceMut<Ols> els_v = model_vec<Ols>(2*2*8);
  for( usize i = 0; i<2*2*8; i++ ) {
    els_feats_v[i] = edge_ls_feats(i/16, (i/8)%2, max<usize>(i%8, 1));
    els_v[i] = Ols::new_(els_feats_v[i].size(), 1.0-1.0/LS_WINDOW, LS_RIDGE, LS_INTERVAL);
  }
  SliceMut<Ols> dls_v = model_vec<Ols>(2);
  for( usize i = 0; i<2; i++ ) {
    dls_v[i] = Ols::new_(10, 1.0-1.0/LS_WINDOW, LS_RIDGE, LS_INTERVAL);
  }
  Arr<Arr<i32, 6>, 2> dc_err_v{};
  for( Arr<i32, 6>& r : dc_err_v ) {
    r.fill(256);
  }
  Arr<i32, 7> ee{};
  ee.fill(256);
  return MModel{
    .t = &t,
    .b = basis(),
    .tabs = tabs,
    .nzt = nzt,
    .m =
    {
      Mixer::new_(M_NIN, SLOTS*8, LR, 1<<13),
      Mixer::new_(M_NIN, SLOTS*130, LR, 1<<13),
      Mixer::new_(M_NIN, SLOTS*80, LR, 1<<13),
      Mixer::new_(M_NIN, SLOTS*3*16, LR, 1<<13),
    },
    .mf = Mixer::new_(5, SLOTS*8, LR_FINAL, 18000),
    .apm1 = Apm::new_(SLOTS*256, APM_RATE, t),
    .apm2 = Apm::new_(SLOTS*512, APM_RATE, t),
    .apm3 = Apm::new_(SLOTS*3*32, APM_RATE, t),
    .x = Arr<i32, M_NIN>{},
    .sel = Arr<usize, 3>{},
    .actx = Arr<usize, 2>{},
    .nzm = Mixer::new_(6, 64*8, LR_COUNT, 1<<14),
    .nzapm = Apm::new_(64*32, APM_RATE, t),
    .dyn_t = model_vec<u32>(3*SLOTS*DYN_B*DYN_C, CTR_INIT),
    .dyn_base = 0,
    .dyn_idx = 0,
    .pred8 = 0,
    .pmu8 = 0,
    .ps8 = 0,
    .pin = 0,
    .pin2 = 0,
    .lap = lap,
    .ls = ls_v,
    .ls_feats = ls_feats_v,
    .ls_err = model_vec<i32>(2*49, 256),
    .spred8 = 0,
    .edge_err = model_vec<Arr<i32, 7> >(3*2*8, ee),
    .els = els_v,
    .els_feats = els_feats_v,
    .dc_err = dc_err_v,
    .dls = dls_v,
    .gcfl = Arr<Arr<i64, 4>, 4>{},
    .planes = move(planes),
    .overflow = false,
  };
}
