#!/bin/sh
# gtm.sh -- build and run gradtest_mix.cpp: finite-difference check of the
# end-to-end gradients of p = SSE(mix2(C0, C1)) (the chain factors main() hands
# back through the stages, and what the mixer's and the counters' updaters get).
#
#   ./gtm.sh [file] [bytes]      (default book1, 200000)
#   CXXEXTRA="-DEKF=0 -DCEKF=0" ./gtm.sh      the Newton updaters
#
# Uses the shipping MOD/ (run ./gc.sh first); touches the C0 table, so it
# needs its memory.
cd "$(dirname "$0")"
T=$(mktemp -d "${TMPDIR:-/tmp}/gtm.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
${CXX:-g++} -std=c++23 -O2 -march=${TARG:-haswell} -DGRAD_TEST -D_FILE_OFFSET_BITS=64 -w $CXXEXTRA -I. gradtest_mix.cpp -o "$T/gradtest_mix" && "$T/gradtest_mix" "$@"
