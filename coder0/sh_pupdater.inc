
// Active parameter state 
// Split into Accum (D/R statistics) / StepRaw (Newton step) / Apply (clip,
// move, box) so the UV2X2 coupled solve can interpose between the halves;
// Update() composes them and is bit-identical to the pre-split code.
template<class cfg> struct ParamUpdater {
  float val;
  float D;
  float R;

  void Init(float init_val) {
    val = init_val;
    D = 0.0f;
    R = cfg::R0;
  }

  // gd = the descent gradient -dL/dtheta accumulated into D; 
  // gr = the cell's own -dL/dtheta and hc = d2p/dtheta2 / p_t, so that gr^2 - hc is
  // the exact d2L/dtheta2 of the cell's -ln p, accumulated into R 
  // (the callers form all three in the logit domain, see Counter::C_Update).
  // gd differs from gr only under A2, where the gradient is blended with
  // the final coder's error while the curvature stays the cell's own.
  // w = weight of this observation (1 = a full event), scaling the loss.
  // Returns the weighted descent gradient (for the Nesterov look-ahead).
  // rg: the Fisher part of R from the descent gradient gd instead of gr
  // wR: weight of the curvature terms (< 0: w); gcl: clip of the descent
  // gradient at gcl * its RMS as R sees it (0 = off)
  // xr: an extra curvature term added to R as it is (weighted by wR)
  INLINE float Accum( float gd, float gr, float hc, float w = 1.0f, bool rg = false, float wR = -1.0f, float gcl = 0.0f, float hl = 1.0f, float xr = 0.0f ) {
    GRAD_HOOK( gd, gr, hc );
    if( gcl > 0.0f ) {
      float rms = sqrtf( (R + cfg::inc) * (1.0f - cfg::momentum_R) );
      gd = clamp( gd, -gcl * rms, gcl * rms );
    }
    float dp_inv = gd * w;
    if( wR < 0.0f ) wR = w;
    float dp2_inv = rg ? (gd * gd) * wR : (gr * gr) * wR;
    float d2p_inv = hc * wR;

    // --- GRADIENT CLIPPING ---
    d2p_inv= clip( d2p_inv, cfg::grad2_clip ) * hl;   // hl: weight of the clipped residual (R role split)
    // -------------------------

    D = D * cfg::momentum_D - dp_inv;
    R = R * cfg::momentum_R + dp2_inv - d2p_inv;
    if( xr != 0.0f ) R += xr * wR;

    D = clip(D,cfg::D_clip);
    R = clamp(R,0.0f,cfg::R_clip);
    return dp_inv;
  }

  // PRIOR: an L2 pull toward th0, lam/2*(val-th0)^2 per (weighted) event,
  // into the gradient sum D and the curvature sum R
  INLINE void Prior( float th0, float lam, float w = 1.0f ) {
    D += lam * (val - th0) * w;
    R += lam * w;
  }

  // soft box: the same pull, only beyond [lo, hi]
  INLINE void SoftBox( float lo, float hi, float lam, float w = 1.0f ) {
    if( val > hi ) { D += lam * (val - hi) * w; R += lam * w; }
    else if( val < lo ) { D += lam * (val - lo) * w; R += lam * w; }
  }

  INLINE float Denom() const { return R + cfg::inc; }

  INLINE float StepRaw() const {
    float safe_R = R + cfg::inc;
    return cfg::NW * D / safe_R;
  }

  // smax: the step limit, cfg::stepMax unless the caller schedules it (A1)
  // awf: anti-windup, D is scaled by awf when the box clamp binds (the
  // step pushed outward); 1 = off, bit for bit
  INLINE void Apply( float step, float lo, float hi, float smax = cfg::stepMax, float awf = 1.0f, float sm = 1.0f ) {
    step = clip(step * sm, smax);

    float nv = val - step;
    val = clamp(nv, lo, hi);
    if( awf != 1.0f && val != nv ) D *= awf;
  }

  // sm: per-parameter step multiplier (SMD); rg: see Accum
  void Update( float gd, float gr, float hc, float lo, float hi, float w, float smax, float awf = 1.0f, float sm = 1.0f, bool rg = false, float wR = -1.0f, float xr = 0.0f ) {
    float dp_inv = Accum(gd, gr, hc, w, rg, wR, 0.0f, 1.0f, xr);
    if( cfg::NAG ) {
      // Nesterov look-ahead: the step from momentum_D*D_new - g instead of D_new
      float Dn = D * cfg::momentum_D - dp_inv;
      Apply( cfg::NW * Dn / (R + cfg::inc), lo, hi, smax, awf, sm );
    } else Apply(StepRaw(), lo, hi, smax, awf, sm);
  }
  // the plain case: descent gradient = own gradient
  void Update( float gr, float hc, float lo, float hi, float w = 1.0f, float smax = cfg::stepMax ) {
    Update( gr, gr, hc, lo, hi, w, smax );
  }

};
