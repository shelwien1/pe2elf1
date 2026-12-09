// ols: struct Ols, included by komla-jpeg.cpp inside namespace kj.

struct Ols {
  usize n = 0;
  f64 lambda = 0.0;
  f64 nu = 0.0;
  SliceMut<f64> a;
  SliceMut<f64> b;
  SliceMut<f64> w;
  SliceMut<f64> l;
  SliceMut<f64> x;
  SliceMut<f64> z;
  u32 cnt = 0;
  u32 interval = 0;

  static Ols new_(usize n, f64 lambda, f64 nu, u32 interval) {
    SliceMut<f64> a = model_vec<f64>(n*n, 0.0);
    SliceMut<f64> b = model_vec<f64>(n, 0.0);
    SliceMut<f64> w = model_vec<f64>(n, 0.0);
    if( n>0 ) {
      w[0] = 0.5;
    }
    if( n>1 ) {
      w[1] = 0.5;
    }
    SliceMut<f64> l = model_vec<f64>(n*n, 0.0);
    SliceMut<f64> x = model_vec<f64>(n, 0.0);
    SliceMut<f64> z = model_vec<f64>(n, 0.0);
    return Ols{n, lambda, nu, a, b, w, l, x, z, 0, interval};
  }

  inline f64 predict(Slice<f64> inp) {
    usize n = this->n;
    copy(inp.begin(), inp.begin()+(isize)n, this->x.begin());
    f64 s = 0.0;
    for( usize i = 0; i<n; i++ ) {
      s += this->w[i]*this->x[i];
    }
    return s;
  }

  inline void update(f64 y) {
    this->update_w(y, 1.0);
  }

  // Update with a per-sample weight (e.g. inverse local variance).
  inline void update_w(f64 y, f64 wt) {
    usize n = this->n;
    f64 lam = this->lambda;
    for( usize i = 0; i<n; i++ ) {
      f64 xi = this->x[i]*wt;
      f64* row = this->a.data()+i*n;
      const f64* xs = this->x.data();
      for( usize j = 0; j<=i; j++ ) {
        row[j] = lam*row[j]+xi*xs[j];
      }
      this->b[i] = lam*this->b[i]+y*xi;
    }
    this->cnt += 1;
    if( this->cnt>=this->interval ) {
      this->cnt = 0;
      this->solve();
    }
  }

  #include "ols_Ols_solve.inc"
};
