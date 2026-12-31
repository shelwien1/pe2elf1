// -------------------------------------------------------------
// mixn.inc -- N-input logistic mixer, N >= 2, fixed point.
//
//   z = G*sum_i w_i*z_i + b,   G = e^gamma,   p = squash( z )
//   w_k = e^W_k/(1 + sum_j<N-1 e^W_j) for k < N-1,   w_N-1 = 1 - the others
//
// The weights are a softmax with the last input as the reference, whose logit is
// 0: positive, their sum 1, and N-1 free numbers for them (one more would be a
// direction that moves no output).  coder0/sh_mixN.inc has the forms.
//
// Learned as in mix2.inc, by an extended Kalman filter, here on theta = (W_0 ..
// W_N-2, b, gamma); dz/dW_k = G*w_k*(z_k - sum_i w_i*z_i).  coder0's MixN had a
// diagonal Newton step for each weight, with a bound on the curvature between them
// against the overshoot of N-1 steps that all move one output; the covariance
// holds that coupling exactly.
//
// N = 2 is Mix2: the same operations on the same numbers, the same stream.
//
// Bounds: mix2.inc's.  The largest W_k - W_j is 2*WBOX <= 32; N <= 15.
// -------------------------------------------------------------

template<class CP_, int N> struct MixN {
  static_assert( N >= 2 && N <= 15 );
  typedef CP_ CP;
  enum { M = N-1, NP = N+1, B = N-1, GM = N, NC = NP*(NP+1)/2 };   // weight logits; parameters; places of b and gamma; covariances
  Sx<24> t[NP];           // W_0 .. W_N-2, b, gamma
  Sx<30> P[NC];           // the upper triangle by rows
  uint   age;

  static constexpr int at( int i, int j ) { return i <= j ? i*NP - i*(i+1)/2 + j : at( j, i ); }
  static INLINE inline Fx<24> Box( int k ) { return k<M ? CP::WBOX : k==B ? CP::BBOX : CP::GBOX; }
  static INLINE inline Fx<30> P0( int k )  { return k<M ? CP::P0W : k==B ? CP::P0B : CP::P0G; }
  static INLINE inline Fx<30> Q( int k )   { return k<M ? CP::QW : k==B ? CP::QB : CP::QG; }
  INLINE Sx<24>& Par( int k ) { return t[k]; }        // coupler.inc
  static constexpr int Kind( int k ) { return k<M ? 0 : k-M+1; }

  struct Pred {
    Fx<24> z, zw, G, s[N];     // the output logit; sum w_i*s_i; the gain; the clipped inputs
    Fx<30> p, w[N];            // squash( z ); the weights
    Fx<24> d[N];               // dz/dz_i: 0 where the input clip binds
  };

  static void* operator new[]( size_t n ) { return zeroed( n ); }
  static void  operator delete[]( void* p ) { free( p ); }

  // seed = the W_k; none: input 0 at mix2's weight against each of the others
  void Init( const Fx<24>* seed = 0 ) {
    *this = MixN{};
    for( int k=0; k<M; k++ ) t[k] = seed ? clip( seed[k], CP::WBOX ) : k==0 ? CP::SEEDW : Fx<24>::zero();
    for( int k=0; k<NP; k++ ) P[at( k,k )] = P0( k );
  }

  INLINE void Weights( Fx<30>* w ) const {
    const Fx<30> one = Fx<30>::one();
    if constexpr( N == 2 ) { w[0] = squash( t[0] ); w[1] = one - w[0]; }
    else {                       // e^(W_k - the largest), so the sum is in [1, N]
      Fx<24> top = Fx<24>::zero(); for( int k=0; k<M; k++ ) top = max( top, Fx<24>( t[k] ) );
      Fx<30> sum = exp<30>( -top ), rest = one;
      for( int k=0; k<M; k++ ) sum += w[k] = exp<30>( Fx<24>( t[k] ) - top );
      const Fx<30> k1 = inv<30>( to<28>( sum ) );
      for( int k=0; k<M; k++ ) rest -= w[k] = mul<30>( w[k], k1 );
      w[M] = max( rest, Fx<30>::zero() );
    }
  }

  INLINE Pred Mix( const Fx<24> (&z)[N] ) const {
    Pred r;
    Weights( r.w );
    r.G = exp<24>( t[GM] ); r.zw = Fx<24>::zero();
    for( int i=0; i<N; i++ ) {
      r.s[i] = clip( z[i], CP::ZM );
      r.d[i] = abs( z[i] ) < CP::ZM ? mul<24>( r.G, r.w[i] ) : Fx<24>::zero();
      r.zw += mul<24>( r.w[i], r.s[i] );
    }
    r.z = mul<24>( r.G, r.zw ) + t[B];
    r.p = squash( r.z );
    return r;
  }

  // the filter's working copy
  struct Filter {
    typedef Fx<24> T; typedef Fx<30> C; typedef Fx<28> V;
    T t[NP]; C P[NC];
    INLINE void Move( const V* q, T e ) { for( int k=0; k<NP; k++ ) t[k] = clip( t[k] + mul<24>( q[k], e ), Box( k ) ); }
    INLINE void Down( const V* q, V k ) {       // P -= k*q*q'
      for( int i=0; i<NP; i++ ) { const V x = clip( mul<28>( k, q[i] ), 4 ); for( int j=i; j<NP; j++ ) P[at( i,j )] -= mul<30>( x, q[j] ); }
    }
    INLINE void Zero( int i, C lam ) {          // observe t[i] = 0 with precision lam
      const C k = quot<30>( lam, C::one() + mul<30>( lam, max( P[at( i,i )], C::zero() ) ) );
      V q[NP]; for( int j=0; j<NP; j++ ) q[j] = to<28>( P[at( i,j )] );
      Move( q, -mul<24>( t[i], k ) ); Down( q, to<28>( k ) );
    }
  };

  // dz/dt: by W_k as a sum over pairs; by b 1; by gamma G*zw
  static INLINE inline void Grad( const Pred& pr, Fx<24>* J ) {
    for( int k=0; k<M; k++ ) {
      J[k] = Fx<24>::zero();
      for( int i=0; i<N; i++ ) if( i != k ) J[k] += mul<24>( mul<24>( pr.G, pr.s[k] - pr.s[i] ), mul<30>( pr.w[k], pr.w[i] ) );
      J[k] = clip( J[k], 64 );
    }
    J[B] = Fx<24>::one(); J[GM] = clip( mul<24>( pr.G, pr.zw ), 64 );
  }

  // ef = dL_final/dz, |ef| <= 16; hf = the final stage's Fisher information in z, <= 4
  INLINE void Update( const int bit, const Pred& pr, const Fx<24> ef, const Fx<28> hf ) {
    typedef Fx<24> T; typedef Fx<28> V;
    const Fx<30> one = Fx<30>::one(), eo = (bit ? Fx<30>::zero() : one) - pr.p;
    const T ee = mul<24>( one - CP::E2E, eo ) - mul<24>( CP::E2E, ef );
    const V own = mul<28>( pr.p, one - pr.p ), blend = own + mul<28>( CP::E2E, hf - own );
    age += (age != ~0u);

    T J[NP]; Grad( pr, J );
    Filter f;
    for( int k=0; k<NP; k++ ) f.t[k] = t[k];
    for( int k=0; k<NC; k++ ) f.P[k] = P[k];
    for( int k=0; k<NP; k++ ) f.P[at( k,k )] = min( f.P[at( k,k )] + Q( k ), P0( k ) );

    V q[NP]; T s = T::zero();
    for( int i=0; i<NP; i++ ) {
      q[i] = to<28>( f.P[at( i,B )] );
      for( int j=0; j<NP; j++ ) if( j != B ) q[i] += mul<28>( f.P[at( i,j )], J[j] );
    }
    const int n = limit_q( q );
    for( int i=0; i<NP; i++ ) s += i==B ? to<24>( q[i] ) : mul<24>( J[i], q[i] );
    s = max( T::raw( s.v >> n ), T::zero() );
    const V h = limit_info( blend, s );
    const Fx<30> k = inv<30>( T::one() + mul<24>( h, s ) );
    f.Move( q, clip( mul<24>( mul<24>( CP::GAIN, ee ), k ), 64 ) );
    f.Down( q, mul<28>( h, k ) );
    if( CP::LAMB.v ) f.Zero( B,  CP::LAMB );
    if( CP::LAMG.v ) f.Zero( GM, CP::LAMG );
    for( int k=0; k<NP; k++ ) t[k] = f.t[k];
    for( int k=0; k<NC; k++ ) P[k] = f.P[k];
    for( int k=0; k<NP; k++ ) if( P[at( k,k )].v < 1 ) P[at( k,k )].v = 1;
  }
};
