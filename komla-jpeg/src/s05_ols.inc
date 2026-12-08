// ===== ols =====
// Online least-squares linear predictor with exponential forgetting.

namespace kj {

struct Ols {
    usize n = 0;
    f64 lambda = 0.0;
    f64 nu = 0.0;
    Vec<f64> a;
    Vec<f64> b;
    Vec<f64> w;
    Vec<f64> l;
    Vec<f64> x;
    Vec<f64> z;
    u32 cnt = 0;
    u32 interval = 0;

    static Ols new_(usize n, f64 lambda, f64 nu, u32 interval) {
        Vec<f64> w(n, 0.0);
        if (n > 0) {
            w[0] = 0.5;
        }
        if (n > 1) {
            w[1] = 0.5;
        }
        return Ols{
            n,
            lambda,
            nu,
            Vec<f64>(n * n, 0.0),
            Vec<f64>(n, 0.0),
            std::move(w),
            Vec<f64>(n * n, 0.0),
            Vec<f64>(n, 0.0),
            Vec<f64>(n, 0.0),
            0,
            interval,
        };
    }

    inline f64 predict(Slice<f64> inp) {
        usize n = this->n;
        std::copy(inp.begin(), inp.begin() + (isize)n, this->x.begin());
        f64 s = 0.0;
        for (usize i = 0; i < n; i++) {
            s += this->w[i] * this->x[i];
        }
        return s;
    }

    inline void update(f64 y) { this->update_w(y, 1.0); }

    // Update with a per-sample weight (e.g. inverse local variance).
    inline void update_w(f64 y, f64 wt) {
        usize n = this->n;
        f64 lam = this->lambda;
        for (usize i = 0; i < n; i++) {
            f64 xi = this->x[i] * wt;
            f64* row = this->a.data() + i * n;
            const f64* xs = this->x.data();
            for (usize j = 0; j <= i; j++) {
                row[j] = lam * row[j] + xi * xs[j];
            }
            this->b[i] = lam * this->b[i] + y * xi;
        }
        this->cnt += 1;
        if (this->cnt >= this->interval) {
            this->cnt = 0;
            this->solve();
        }
    }

    void solve() {
        usize n = this->n;
        Arr<f64, 64> inv{};
        for (usize i = 0; i < n; i++) {
            for (usize j = 0; j <= i; j++) {
                f64 s = this->a[i * n + j];
                if (i == j) {
                    s += this->nu;
                }
                const f64* li = this->l.data() + i * n;
                const f64* lj = this->l.data() + j * n;
                for (usize k = 0; k < j; k++) {
                    s -= li[k] * lj[k];
                }
                if (i == j) {
                    if (!(s > 1e-9)) {
                        return;
                    }
                    f64 d = std::sqrt(s);
                    this->l[i * n + i] = d;
                    inv[i] = 1.0 / d;
                } else {
                    this->l[i * n + j] = s * inv[j];
                }
            }
        }
        for (usize i = 0; i < n; i++) {
            f64 s = this->b[i];
            for (usize k = 0; k < i; k++) {
                s -= this->l[i * n + k] * this->z[k];
            }
            this->z[i] = s * inv[i];
        }
        for (usize i = n; i-- > 0;) {
            f64 s = this->z[i];
            for (usize k = i + 1; k < n; k++) {
                s -= this->l[k * n + i] * this->w[k];
            }
            this->w[i] = s * inv[i];
        }
    }
};

}  // namespace kj
