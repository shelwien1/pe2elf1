// Compiles ../../src via ffi.cpp into a static library (sections chosen by KJ_SECTIONS, e.g. "BYTECM,FAST").
use std::process::Command;
fn main() {
    let out = std::env::var("OUT_DIR").unwrap();
    let here = std::env::var("CARGO_MANIFEST_DIR").unwrap();
    let src = format!("{here}/../../src");
    let secs = std::env::var("KJ_SECTIONS").unwrap_or_default();
    let mut c = Command::new(std::env::var("CXX").unwrap_or("g++".into()));
    c.args(["-std=c++20", "-O2", "-fwrapv", "-ffp-contract=off", "-fno-strict-aliasing", "-c", "-o"]).arg(format!("{out}/ffi.o")).arg(format!("-I{src}")).arg(format!("{here}/ffi.cpp"));
    for s in secs.split(',').filter(|s| !s.is_empty()) {
        c.arg(format!("-DKJ_FFI_{s}"));
    }
    if let Ok(x) = std::env::var("KJ_CXXFLAGS") {
        c.args(x.split_whitespace());
    }
    let st = c.status().expect("g++");
    assert!(st.success(), "C++ compile failed");
    let st = Command::new("ar").args(["rcs"]).arg(format!("{out}/libkjffi.a")).arg(format!("{out}/ffi.o")).status().unwrap();
    assert!(st.success());
    println!("cargo:rustc-link-search=native={out}");
    println!("cargo:rustc-link-lib=static=kjffi");
    println!("cargo:rustc-link-lib=dylib=stdc++");
    println!("cargo:rerun-if-env-changed=KJ_SECTIONS");
    println!("cargo:rerun-if-env-changed=KJ_CXXFLAGS");
    println!("cargo:rerun-if-changed={here}/ffi.cpp");
    println!("cargo:rerun-if-changed={src}");
}
