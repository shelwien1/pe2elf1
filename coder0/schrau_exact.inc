// schrau_exact.inc -- schrau.inc's names on exact libm math, for the gradient
// tests (-DGRAD_TEST): Schraudolph's functions are piecewise linear, so finite
// differences through them miss the analytic derivatives by a few percent.
inline float logf_schraudolph(float x) { return ::logf(x); }
inline float expf_schraudolph(float x) { return ::expf(x); }
inline float sq_schraudolph(float x)   { return 1.0f/(1.0f+::expf(-x)); }
inline float st_schraudolph(float p)   { return ::logf(p/(1.0f-p)); }
inline float tanhf_schraudolph(float x){ return ::tanhf(x); }
#define SCHRAUDOLPH 1
#define logf(x) logf_schraudolph(x)
#define expf(x) expf_schraudolph(x)
#define sq(x)   sq_schraudolph(x)
#define st(x)   st_schraudolph(x)
#define tanhf(x) tanhf_schraudolph(x)
