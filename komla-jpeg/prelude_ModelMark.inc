// prelude: struct ModelMark, included by komla-jpeg.cpp inside namespace kj.

/// Scratch model memory: what `model_vec` hands out while a mark lives is released at its end.
struct ModelMark {
  usize at = g_model_used;
  ModelMark() = default;
  ~ModelMark() {
    g_model_used = at;
  }

  ModelMark(const ModelMark&) = delete;
  ModelMark& operator=(const ModelMark&) = delete;
};
