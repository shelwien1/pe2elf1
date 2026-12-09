// strong: struct SBase, included by komla-jpeg.cpp inside namespace kj.

/// SSE2 on x86-64, SIMD128 on WebAssembly, scalar elsewhere. (C++: the kernels of SSimdOps,
/// which Rust's SBase forwards to, and the default `sums` of SLanes)
struct SBase : SLanes, SSimdOps {};
