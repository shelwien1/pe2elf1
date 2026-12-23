// vec.h - vector types, the mode-product kernels and the thread pool.
//
// LAYOUT.  Every activation element is a vector of 16 lanes, one lane per
// SAMPLE (training) or per parallel BLOCK (coding), so an n-mode product is the
// same loop whatever the tensor order, the matrix shape or the grouping:
//     Y[o][f] = sum_i M[o][i]*X[i][f]
// with f running over the fibers and every X/Y element 16 lanes wide.  Zero
// weights are skipped by walking a compressed list of the non-zero ones.
//
// GCC/clang vector extensions rather than intrinsics: one zmm with AVX-512, two
// ymm with AVX2, and the same source for the Windows clang build.
#pragma once

constexpr int LANES = 16;
typedef float   v16f __attribute__((vector_size(64)));
typedef int32_t v16i __attribute__((vector_size(64)));

static INLINE v16f vset(float x) { return x-(v16f){}; }
static INLINE v16i vset(int x) { return x-(v16i){}; }

static INLINE float hsum(v16f a) {
  float s = 0;
  for( int i = 0; i<LANES; i++ )
    s += a[i];
  return s;
}

// lane sums of 16 vectors, as one vector
static INLINE v16f hsum16(const v16f* a) {
#if defined(__AVX512F__)
  __m512 t[16], u[16];
  int i;
  for( i = 0; i<8; i++ ) {
    __m512 x = (__m512)a[2*i], y = (__m512)a[2*i+1];
    t[i] = _mm512_add_ps(_mm512_unpacklo_ps(x, y), _mm512_unpackhi_ps(x, y));
  }
  for( i = 0; i<4; i++ ) {
    __m512d x = _mm512_castps_pd(t[2*i]), y = _mm512_castps_pd(t[2*i+1]);
    u[i] = _mm512_add_ps(_mm512_castpd_ps(_mm512_unpacklo_pd(x, y)),
                         _mm512_castpd_ps(_mm512_unpackhi_pd(x, y)));
  }
  for( i = 0; i<2; i++ )
    t[i] = _mm512_add_ps(_mm512_shuffle_f32x4(u[2*i], u[2*i+1], 0x88),
                         _mm512_shuffle_f32x4(u[2*i], u[2*i+1], 0xDD));
  return (v16f)_mm512_add_ps(_mm512_shuffle_f32x4(t[0], t[1], 0x88),
                             _mm512_shuffle_f32x4(t[0], t[1], 0xDD));
#else
  v16f r;
  for( int i = 0; i<16; i++ )
    r[i] = hsum(a[i]);
  return r;
#endif
}

// 2^x for x in about [-126,126]; relative error ~2e-7
static INLINE v16f vexp2(v16f x) {
  x = x<-126.0f ? vset(-126.0f) : x;
  v16i i = __builtin_convertvector(x, v16i);
  i += (__builtin_convertvector(i, v16f)>x);          // floor (true is -1)
  v16f f = x-__builtin_convertvector(i, v16f);
  v16f p = vset(1.8775767e-3f);
  p = p*f+8.9893397e-3f;
  p = p*f+5.5826318e-2f;
  p = p*f+2.4015361e-1f;
  p = p*f+6.9315308e-1f;
  p = p*f+9.9999994e-1f;
  return p*(v16f)((i+127)<<23);
}

// The non-zero entries of one no x ni matrix, row by row.
template <typename T> struct SpMat {
  std::vector<int> ptr;
  std::vector<uint16_t> idx;
  std::vector<T> val;

  // stride_o/stride_i address a[o*stride_o+i*stride_i], so a transpose is the
  // same call with the strides (and the sizes) swapped
  template <typename S>
  void Build(const S* a, int no, int ni, int stride_o, int stride_i) {
    ptr.resize(no+1);
    idx.resize(no*ni);
    val.resize(no*ni);
    int n = 0;
    for( int o = 0; o<no; o++ ) {
      ptr[o] = n;
      for( int i = 0; i<ni; i++ ) {
        S w = a[o*stride_o+i*stride_i];
        if( w!=0 )
          idx[n] = i, val[n] = T(w), n++;
      }
    }
    ptr[no] = n;
  }
};

// Where a mode product's fibers live: si/sf are the element strides along the
// contracted mode and along the fiber index, for the input (x) and the output.
struct Fibers { int nf, six, sfx, soy, sfy; };

// Y = M*X, or Y += M*X with ADD.
template <int ADD, typename V, typename T>
static void ModeMul(const SpMat<T>& M, int no, const V* X, V* Y, const Fibers& f) {
  for( int o = 0; o<no; o++ ) {
    const int b = M.ptr[o], e = M.ptr[o+1];
    V* y = Y+o*f.soy;
    int p = 0;
    for( ; p+8<=f.nf; p += 8 ) {
      V a0 = {}, a1 = {}, a2 = {}, a3 = {}, a4 = {}, a5 = {}, a6 = {}, a7 = {};
      const V* x0 = X+p*f.sfx;
      const int s = f.sfx;
      for( int k = b; k<e; k++ ) {
        const V* x = x0+M.idx[k]*f.six;
        const V w = vset(M.val[k]);
        a0 += w*x[0];   a1 += w*x[s];   a2 += w*x[2*s]; a3 += w*x[3*s];
        a4 += w*x[4*s]; a5 += w*x[5*s]; a6 += w*x[6*s]; a7 += w*x[7*s];
      }
      V* q = y+p*f.sfy;
      const int t = f.sfy;
      if( ADD ) {
        q[0] += a0;   q[t] += a1;   q[2*t] += a2; q[3*t] += a3;
        q[4*t] += a4; q[5*t] += a5; q[6*t] += a6; q[7*t] += a7;
      } else {
        q[0] = a0;   q[t] = a1;   q[2*t] = a2; q[3*t] = a3;
        q[4*t] = a4; q[5*t] = a5; q[6*t] = a6; q[7*t] = a7;
      }
    }
    for( ; p<f.nf; p++ ) {
      V a = {};
      const V* x = X+p*f.sfx;
      for( int k = b; k<e; k++ )
        a += vset(M.val[k])*x[M.idx[k]*f.six];
      if( ADD ) y[p*f.sfy] += a; else y[p*f.sfy] = a;
    }
  }
}

// dM[o][i] += sum over fibers and lanes of dY[o][f]*X[i][f]
static void ModeGrad(float* dM, int no, int ni, const v16f* X, const v16f* dY,
                     const Fibers& f) {
  ALIGN(64) v16f a[256];
  for( int o = 0; o<no; o++ ) {
    const v16f* dy = dY+o*f.soy;
    int i = 0;
    for( ; i+8<=ni; i += 8 ) {
      v16f a0 = {}, a1 = {}, a2 = {}, a3 = {}, a4 = {}, a5 = {}, a6 = {}, a7 = {};
      const v16f* x0 = X+i*f.six;
      const int s = f.six;
      for( int p = 0; p<f.nf; p++ ) {
        const v16f d = dy[p*f.sfy];
        const v16f* x = x0+p*f.sfx;
        a0 += d*x[0];   a1 += d*x[s];   a2 += d*x[2*s]; a3 += d*x[3*s];
        a4 += d*x[4*s]; a5 += d*x[5*s]; a6 += d*x[6*s]; a7 += d*x[7*s];
      }
      a[i] = a0;   a[i+1] = a1; a[i+2] = a2; a[i+3] = a3;
      a[i+4] = a4; a[i+5] = a5; a[i+6] = a6; a[i+7] = a7;
    }
    for( ; i<ni; i++ ) {
      v16f s = {};
      for( int p = 0; p<f.nf; p++ )
        s += dy[p*f.sfy]*X[i*f.six+p*f.sfx];
      a[i] = s;
    }
    float* g = dM+o*ni;
    for( i = 0; i+16<=ni; i += 16 ) {
      v16f h = hsum16(a+i);
      for( int j = 0; j<16; j++ )
        g[i+j] += h[j];
    }
    for( ; i<ni; i++ )
      g[i] += hsum(a[i]);
  }
}

// ---------------------------------------------------------------------------
// A fork-join pool: Run(n, f) calls f(job, thread) for job = 0..n-1.
// ---------------------------------------------------------------------------
struct Pool {
  std::vector<std::thread> th;
  std::mutex mx;
  std::condition_variable cv, cv_done;
  std::function<void(int, int)> fn;
  std::atomic<int> next;
  int n_jobs, active, gen, quit, n_threads;

  Pool() : next(0), n_jobs(0), active(0), gen(0), quit(0), n_threads(1) {}
  ~Pool() {
    { std::unique_lock<std::mutex> l(mx); quit = 1; }
    cv.notify_all();
    for( auto& t : th ) t.join();
  }
  void Init(int n) {
    n_threads = n<1 ? 1 : n;
    for( int i = 1; i<n_threads; i++ )
      th.emplace_back([this, i] { Worker(i); });
  }
  void Work(int t) {
    for( int j; (j = next.fetch_add(1))<n_jobs; )
      fn(j, t);
  }
  void Worker(int t) {
#if defined(__SSE3__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
    int seen = 0;
    for(;;) {
      {
        std::unique_lock<std::mutex> l(mx);
        cv.wait(l, [&] { return quit || gen!=seen; });
        if( quit ) return;
        seen = gen;
      }
      Work(t);
      std::unique_lock<std::mutex> l(mx);
      if( --active==0 ) cv_done.notify_one();
    }
  }
  void Run(int n, std::function<void(int, int)> f) {
    if( n_threads==1 || n<=1 ) {
      for( int j = 0; j<n; j++ ) f(j, 0);
      return;
    }
    {
      std::unique_lock<std::mutex> l(mx);
      fn = std::move(f);
      n_jobs = n;
      next = 0;
      active = n_threads-1;
      gen++;
    }
    cv.notify_all();
    Work(0);
    std::unique_lock<std::mutex> l(mx);
    cv_done.wait(l, [&] { return active==0; });
  }
};

// A spinning barrier for the threads of one Pool::Run: the lockstep loop
// meets twice per byte and a training team several times per step, too often
// for a condition variable.  The threads must all be running: give Pool::Run
// no more jobs than it has threads.
struct SpinBarrier {
  std::atomic<int> count{0}, gen{0};
  const int n;
  explicit SpinBarrier(int k) : n(k) {}
  void Wait() {
    const int g = gen.load(std::memory_order_acquire);
    if( count.fetch_add(1, std::memory_order_acq_rel)+1==n ) {
      count.store(0, std::memory_order_relaxed);
      gen.fetch_add(1, std::memory_order_release);
      return;
    }
    for( int spin = 0; gen.load(std::memory_order_acquire)==g; spin++ ) {
      if( spin<256 ) {
#if defined(__SSE2__)
        _mm_pause();
#endif
      } else std::this_thread::yield();
    }
  }
};
