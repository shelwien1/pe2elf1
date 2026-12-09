// model: MModel::value, included in the body of struct MModel (model_MModel.inc).

/// Codes a value given contexts already selected in all tables. `self.pred8` is the
/// prediction (1/8 units; for magnitudes only its absolute value matters); `pmu8`/`ps8`
/// describe the parametric model.
template <class C>
i32 value(C& coder, i32 v, bool may_be_zero) {
  u32 a = uabs32(v);
  i64 pa = (i64)uabs32(this->pred8);
  bool on = this->ps8!=0;
  if( may_be_zero ) {
    this->set_dyn(S_ZERO, pa-4);
    if( on ) {
      this->set_param(1, 0, None);
    }
    if( this->bit(coder, S_ZERO, (u32)(a!=0))==0 ) {
      this->pin = 0;
      this->pin2 = 0;
      return 0;
    }
  }
  u32 e_true = a==0 ? 0u : 31-lz32(a);
  // (a DC residual from damaged coefficients can exceed the exponent cap below)
  this->overflow = this->overflow||(e_true>14);
  u32 e = 0;
  while( e<14 ) {
    usize slot = S_EXP+min<usize>((usize)e, 7);
    this->set_dyn(slot, pa-(((i64)16<<e)-4));
    if( on ) {
      this->set_param((i64)2<<e, (i64)1<<e, None);
    }
    if( this->bit(coder, slot, (u32)(e_true>e))==0 ) {
      break;
    }
    e += 1;
  }
  i64 lo = (i64)1<<e;
  for( u32 i = e; i-->0; ) {
    u32 bit = (a>>i)&1;
    usize slot;
    if( e==1 ) {
      slot = S_M1;
    } else if( e==2 ) {
      if( i==1 ) {
        slot = S_M2;
      } else {
        slot = S_M2+1+(usize)((lo>>1)&1);
      }
    } else {
      if( i==e-1 ) {
        slot = S_M3;
      } else {
        slot = S_M3+1;
      }
    }
    i64 mid = lo+((i64)1<<i);
    this->set_dyn(slot, pa-(8*mid-4));
    if( on ) {
      this->set_param(mid, lo, Option<i64>(lo+((i64)2<<i)));
    }
    if( this->bit(coder, slot, bit)!=0 ) {
      lo = mid;
    }
  }
  i32 m = (i32)lo;
  u32 close = (u32)min<u64>(uabs64((i64)uabs32(this->pred8)-8*(i64)m)>>3, 255);
  this->dyn_idx = this->dyn_base/(SLOTS*DYN_B*DYN_C)*(SLOTS*DYN_B*DYN_C)+
                  (S_SIGN*DYN_B+dbucket((i64)this->spred8))*DYN_C+(usize)min<u32>(mb(close), 7);
  if( on ) {
    i64 m8 = 8*(i64)m;
    i64 fp = this->cdf(m8+4, 0)-this->cdf(m8-4, 0);
    i64 fneg = this->cdf(-m8+4, 0)-this->cdf(-m8-4, 0);
    this->pin = this->stretch_ratio(fneg, fp+fneg);
    fp = this->cdf(m8+4, 1)-this->cdf(m8-4, 1);
    fneg = this->cdf(-m8+4, 1)-this->cdf(-m8-4, 1);
    this->pin2 = this->stretch_ratio(fneg, fp+fneg);
  }
  u32 neg = this->bit(coder, S_SIGN, (u32)(v<0));
  this->pin = 0;
  this->pin2 = 0;
  if( neg!=0 ) {
    return -m;
  } else {
    return m;
  }
}
