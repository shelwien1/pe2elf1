// ols: Ols::solve, included in the body of struct Ols (ols_Ols.inc).

void solve() {
  usize n = this->n;
  Arr<f64, 64> inv{};
  for( usize i = 0; i<n; i++ ) {
    for( usize j = 0; j<=i; j++ ) {
      f64 s = this->a[i*n+j];
      if( i==j ) {
        s += this->nu;
      }
      const f64* li = this->l.data()+i*n;
      const f64* lj = this->l.data()+j*n;
      for( usize k = 0; k<j; k++ ) {
        s -= li[k]*lj[k];
      }
      if( i==j ) {
        if( !(s>1e-9) ) {
          return;
        }
        f64 d = sqrt(s);
        this->l[i*n+i] = d;
        inv[i] = 1.0/d;
      } else {
        this->l[i*n+j] = s*inv[j];
      }
    }
  }
  for( usize i = 0; i<n; i++ ) {
    f64 s = this->b[i];
    for( usize k = 0; k<i; k++ ) {
      s -= this->l[i*n+k]*this->z[k];
    }
    this->z[i] = s*inv[i];
  }
  for( usize i = n; i-->0; ) {
    f64 s = this->z[i];
    for( usize k = i+1; k<n; k++ ) {
      s -= this->l[k*n+i]*this->w[k];
    }
    this->w[i] = s*inv[i];
  }
}
