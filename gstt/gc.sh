#!/bin/sh
# Linux build, the counterpart of coder0's gc.bat: one translation unit.
# -ffast-math is not used: the training forward pass has to round like the
# integer path it simulates.
CXX=${CXX:-clang++}
$CXX -std=c++17 -O3 -march=native -fno-math-errno -ffp-contract=off -pthread \
  -Wall -Wno-unused-function -Wno-psabi gstt.cpp -o gstt "$@"
