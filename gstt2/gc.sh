#!/bin/sh
# Linux build: one translation unit.  -ffast-math is not used: the training
# forward pass has to round like the integer inference it simulates.
# OpenCL (gstt2 l, -d N) needs only the headers (<CL/cl.h>) to build;
# libOpenCL is opened at run time.  gstt2dec: the decoder alone.
CXX=${CXX:-clang++}
$CXX -std=c++17 -O3 -march=native -fno-math-errno -ffp-contract=off -pthread \
  -Wall -Wno-unused-function -Wno-psabi gstt2.cpp -o gstt2 -ldl "$@" &&
$CXX -std=c++17 -O3 -march=native -Wall gstt2dec.cpp -o gstt2dec
