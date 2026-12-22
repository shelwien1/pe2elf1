#!/bin/sh
# gt.sh -- build and run gradtest.cpp: the RTRL traces, gradients and curvature
# terms of Counter::C_Update against a double-precision reference.
cd "$(dirname "$0")"
T=$(mktemp -d "${TMPDIR:-/tmp}/gt.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
${CXX:-g++} -std=c++23 -O2 -march=${TARG:-haswell} -ffp-contract=off -DGRAD_TEST -D_FILE_OFFSET_BITS=64 -w -I. gradtest.cpp -o "$T/gradtest" && "$T/gradtest"
