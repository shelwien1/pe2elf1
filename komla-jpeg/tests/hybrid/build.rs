// Compiles the C++ port (../../komla-jpeg.cpp and the .inc files it includes, through ffi.cpp)
// into a static library.
use std::process::Command;
fn main() {
    let out = std::env::var("OUT_DIR").unwrap();
    let here = std::env::var("CARGO_MANIFEST_DIR").unwrap();
    let src = format!("{here}/../..");
    let mut c = Command::new(std::env::var("CXX").unwrap_or("clang++".into()));
    c.args(["-std=c++17", "-O2", "-fwrapv", "-ffp-contract=off", "-fno-strict-aliasing", "-fno-exceptions", "-fno-rtti", "-nostdinc++", "-march=x86-64-v3", "-mprefer-vector-width=128", "-c", "-o"]).arg(format!("{out}/ffi.o")).arg(format!("-I{src}")).arg(format!("{here}/ffi.cpp"));
    // (the build target, as the Makefile's ARCH; KJ_CXXFLAGS="-march=x86-64" for the SSE2 paths)
    if let Ok(x) = std::env::var("KJ_CXXFLAGS") {
        c.args(x.split_whitespace());
    }
    let st = c.status().expect("C++ compiler");
    assert!(st.success(), "C++ compile failed");
    let st = Command::new("ar").args(["rcs"]).arg(format!("{out}/libkjffi.a")).arg(format!("{out}/ffi.o")).status().unwrap();
    assert!(st.success());
    println!("cargo:rustc-link-search=native={out}");
    println!("cargo:rustc-link-lib=static=kjffi");
    println!("cargo:rerun-if-env-changed=KJ_CXXFLAGS");
    println!("cargo:rerun-if-changed={here}/ffi.cpp");
    println!("cargo:rerun-if-changed={src}/komla-jpeg.cpp");
    for e in std::fs::read_dir(&src).unwrap() {
        let p = e.unwrap().path();
        if p.extension().map_or(false, |x| x == "inc") {
            println!("cargo:rerun-if-changed={}", p.display());
        }
    }
}
