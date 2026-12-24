#!/bin/sh
clang++ -std=c++17 -O3 -march=native -pthread -Wall -Wno-unused-function -Wno-invalid-feature-combination "$(dirname $0)/banktest.cpp" -o ${1:-/tmp/bt}
