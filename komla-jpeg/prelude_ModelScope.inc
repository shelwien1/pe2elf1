// prelude: struct ModelScope, included by komla-jpeg.cpp inside namespace kj.

struct ModelScope {
  ModelScope() {
    if( g_model_open ) panic("two models in use at once");
    g_model_open = true;
    g_model_used = 0;
  }

  ~ModelScope() {
    g_model_open = false;
  }

  ModelScope(const ModelScope&) = delete;
  ModelScope& operator=(const ModelScope&) = delete;
};
