#!/bin/sh
# ft.sh -- build and run fixtest.cpp: the fixed-point functions and the derived
# constants against long double.
cd "$(dirname "$0")"
T=$(mktemp -d "${TMPDIR:-/tmp}/ft.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT; trap 'exit 130' INT TERM HUP
${CXX:-g++} -std=c++23 -O2 -w fixtest.cpp -o "$T/fixtest" && "$T/fixtest"
