#!/bin/sh
# Usage: setup.sh <Rust komla-jpeg crate dir>
# Creates src/ of the hybrid crate: the Rust komla-jpeg with hooks routing selected codec entry
# points to the C++ port. Build:  (cd ../.. && make priors.inc) && cargo build --release
# Run:    KJ_CPP=bytecm,lite,fast target/release/komla-jpeg-hybrid c -f in.jpg out.komla
set -e
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$here/src"
cp "$1/src/fast_priors.bin" "$1/src/strong_priors.bin" "$here/src/"
python3 -I "$here/patch.py" "$1/src/main.rs" "$here/src/main.rs" "$here/hy.rs"
