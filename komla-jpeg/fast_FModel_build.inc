// fast: FModel::build, included in the body of struct FModel (fast_FModel.inc).

static FModel build() {
  Vec<u32> geo;
  for( u32 t = 0; t<(u32)NTOK; t++ ) geo.push_back((u32)1<<(14-t));
  Slice<u32> geo1 = Slice<u32>(geo).subspan(1);
  const Arr<u32, 8> w8 = {8, 8, 8, 8, 8, 8, 8, 8};
  const Arr<u32, 7> w7 = {8, 8, 8, 8, 8, 8, 8};
  const Arr<u32, 8> wnze = {64, 32, 16, 8, 4, 2, 1, 1};
  FCdf flat8 = FCdf::new_(8, w8);
  FModel m{
    FTable::new_(2*NNZB*F_NLUMA, 7, FCdf::new_(7, w7)),
    FTable::new_(2*NNZB*F_NLUMA*7, 8, flat8),
    FCountedBits::new_(2*NREM*49*NEQ),
    FTable::new_(2*NREM8*NKZ*NEQ, NTOK-1, FCdf::new_(NTOK-1, geo1)),
    FTable::new_(2*2*8*8, 8, FCdf::new_(8, wnze)),
    FCountedBits::new_(2*2*7*4*NPB*NAQ*NBE),
    FTable::new_(2*2*4*NTOK*NAQ*NBE, NTOK-1, FCdf::new_(NTOK-1, geo1)),
    FBits::new_(2*2*NTOK*7*2),
    FTable::new_(4, 8, flat8),
    FTable::new_(2*8*4*4, NTOK, FCdf::new_(NTOK, geo)),
    FBits::new_(2*2*5*5),
  };
  if( !F_PRIORS.empty()&&!g_no_priors ) {
    Slice<u8> p = F_PRIORS;
    bool ok = m.nz_hi.load(p)&&m.nz_lo.load(p)&&m.zero.load(p)&&m.mag.load(p)&&m.nze.load(p)&&m.ezero.load(p)&&m.emag.load(p)&&m.esign.load(p)&&m.esc.load(p)&&m.dc.load(p)&&m.emant.load(p);
    if( !(ok&&p.empty()) ) panic("priors do not match the model");
  }
#ifdef KJ_TRAIN
  train_attach(m.nz_hi, "f.nz_hi");
  train_attach(m.nz_lo, "f.nz_lo");
  train_attach(m.zero, "f.zero");
  train_attach(m.mag, "f.mag");
  train_attach(m.nze, "f.nze");
  train_attach(m.ezero, "f.ezero");
  train_attach(m.emag, "f.emag");
  train_attach(m.esign, "f.esign");
  train_attach(m.esc, "f.esc");
  train_attach(m.dc, "f.dc");
  train_attach(m.emant, "f.emant");
#endif
  return m;
}
