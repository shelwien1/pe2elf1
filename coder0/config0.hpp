// --- Configuration Struct Declarations ---

#define def_Config(Config) struct Config {\
  static const float momentum_D, momentum_R, NW, inc, stepMax, minVal,maxVal, grad2_clip, D_clip, R_clip, R0; \
  static const int NAG; };

// Parameter bundles of the two counter tables the mixer blends: C0_* and
// C1_* constants from IDX/sh_model-C0.idx / -C1.idx.  Same cell, same
// derived constants, independent knobs; the context each table is indexed
// by is its .idx's Index Cx.
#define CP_NAME     CP_C0
#define CP_PFX      C0_
#include "config.hpp"

#define CP_NAME     CP_C1
#define CP_PFX      C1_
#include "config.hpp"

// Parameter bundle of the SSE cells: S0_* constants from IDX/sh_model-S0.idx.
#define CP_NAME     CP_S0
#define CP_PFX      S0_
#define CP_SSE      1
#include "config.hpp"

