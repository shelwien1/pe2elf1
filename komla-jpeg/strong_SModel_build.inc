// strong: SModel::build, included in the body of struct SModel (strong_SModel.inc).

static SModel build() {
  Vec<u32> geo;
  for( u32 t = 0; t<(u32)NTOK; t++ ) {
    geo.push_back((u32)1<<(14-t));
  }
  Slice<u32> geo1 = Slice<u32>(geo).subspan(1);
  const Arr<u32, 8> w8 = {8, 8, 8, 8, 8, 8, 8, 8};
  const Arr<u32, 7> w7 = {8, 8, 8, 8, 8, 8, 8};
  const Arr<u32, 8> wn = {64, 32, 16, 8, 4, 2, 1, 1};
  SCdf flat8 = SCdf::new_(8, w8);
  SModel m;
  m.nz_hi = STable::new_(NNZB*(1+S_NLUMA), 7, SCdf::new_(7, w7));
  m.nz_lo = STable::new_(NNZB*(1+S_NLUMA)*7, 8, flat8);
  m.zero = SCountedBits::new_(2*NREM*49*NEQ);
  m.mag = STable::new_(2*NREM8*NKZ*NEQ, NTOK-1, SCdf::new_(NTOK-1, geo1));
  m.nze = STable::new_(2*6*(12*8+8*NXE), 8, SCdf::new_(8, wn));
  m.ezero = SCountedBits::new_(2*2*7*4*NPB*NAQ*NBE);
  m.emag = STable::new_(2*2*4*NTOK*NAQ*NBE*4, NTOK-1, SCdf::new_(NTOK-1, geo1));
  m.esign = SCountedBits::new_(ESIGN_DC+2*4*5*5*2);
  m.esc = STable::new_(4*4, 8, flat8);
  m.dc = STable::new_(2*11*4*4*10, NTOK, SCdf::new_(NTOK, geo));
  m.emant = SCountedBits::new_(EMANT3+4*4*4*7);
  m.isign = SCountedBits::new_(ISIGN_X+(NXR-1)*ISIGN_XC);
  m.imant = SCountedBits::new_(2*11*5*2);
  m.csign = SCountedBits::new_(2*NXS*3);
  m.lsw = model_vec<i16>(NLS, 0);
  m.eg = model_vec<Arr<u32, NEG> >(1152, Arr<u32, NEG>{1, 1, 1, 1, 0, 1, 1, 1, 1});
  for( auto& x : m.edc ) {
    x = Arr<u32, NDGS>{1, 1, 1, 0, 1, 1, 1, 1, 1};
  }
  for( auto& x : m.edw ) {
    x = Arr<u32, NDG>{1, 1, 0, 1, 1};
  }
  for( auto& x : m.edm ) {
    x = Arr<u32, NDG>{0, 1, 1, 1, 1};
  }
  m.ezero2 = SCountedBits::new_(2*2*7*8*8*4);
  m.emag2 = STable::new_(2*2*7*NTOK*NAQ*4, NTOK-1, SCdf::new_(NTOK-1, geo1));
  m.emag3 = STable::new_(2*2*7*NTOK*12*4, NTOK-1, SCdf::new_(NTOK-1, geo1));
  m.mag2 = STable::new_(2*49*NEQ*8, NTOK-1, SCdf::new_(NTOK-1, geo1));
  m.mag3 = STable::new_(5*2*49*NREM, NTOK-1, SCdf::new_(NTOK-1, geo1));
  m.dc2 = STable::new_(24*16*10, NTOK, SCdf::new_(NTOK, geo));
  m.nz_hi2 = STable::new_(2*NNZB*NNZB, 7, SCdf::new_(7, w7));
  m.nz_lo2 = STable::new_(2*NNZB*NNZB*7, 8, flat8);
  m.nze2 = STable::new_(2*2*8*8*8, 8, SCdf::new_(8, wn));
  m.emant2 = SCountedBits::new_(2*EMANT2_2);
  m.imant2 = SCountedBits::new_(2*IMANT2_2);
  m.emag_w = Walk::new_(2*2*7*4);
  m.nz_lo_w = Walk::new_(2);
  m.nze_w = Walk::new_(2);
  if( !S_PRIORS.empty()&&!g_no_priors ) {
    Slice<u8> p = S_PRIORS;
    bool ok = m.nz_hi.load(p)&&m.nz_lo.load(p)&&m.zero.load(p)&&m.mag.load(p)&&m.nze.load(p)&&m.ezero.load(p)&&
              m.emag.load(p)&&m.esign.load(p)&&m.esc.load(p)&&m.dc.load(p)&&m.emant.load(p)&&m.isign.load(p)&&
              m.imant.load(p)&&m.csign.load(p);
    ok = ok&&m.ezero2.load(p)&&m.emag2.load(p)&&m.emag3.load(p)&&m.mag2.load(p)&&m.mag3.load(p)&&m.dc2.load(p)&&
         m.nz_hi2.load(p)&&m.nz_lo2.load(p)&&m.nze2.load(p)&&m.emant2.load(p)&&m.imant2.load(p);
    if( !(ok&&p.size()==2*NLS) ) {
      panic("priors do not match the model");
    }
    for( usize i = 0; i<m.lsw.size(); i++ ) {         // (p.size() == 2 * NLS: asserted above)
      m.lsw[i] = (i16)(u16)((u16)p[2*i]|(u16)((u16)p[2*i+1]<<8));
    }
  }
#ifdef KJ_TRAIN
  train_attach(m.nz_hi, "s.nz_hi");
  train_attach(m.nz_lo, "s.nz_lo");
  train_attach(m.zero, "s.zero");
  train_attach(m.mag, "s.mag");
  train_attach(m.nze, "s.nze");
  train_attach(m.ezero, "s.ezero");
  train_attach(m.emag, "s.emag");
  train_attach(m.esign, "s.esign");
  train_attach(m.esc, "s.esc");
  train_attach(m.dc, "s.dc");
  train_attach(m.emant, "s.emant");
  train_attach(m.isign, "s.isign");
  train_attach(m.imant, "s.imant");
  train_attach(m.csign, "s.csign");
  train_attach(m.ezero2, "s.ezero2");
  train_attach(m.emag2, "s.emag2");
  train_attach(m.emag3, "s.emag3");
  train_attach(m.mag2, "s.mag2");
  train_attach(m.mag3, "s.mag3");
  train_attach(m.dc2, "s.dc2");
  train_attach(m.nz_hi2, "s.nz_hi2");
  train_attach(m.nz_lo2, "s.nz_lo2");
  train_attach(m.nze2, "s.nze2");
  train_attach(m.emant2, "s.emant2");
  train_attach(m.imant2, "s.imant2");
#endif
  return m;
}
