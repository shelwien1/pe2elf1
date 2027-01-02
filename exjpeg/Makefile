CXX      ?= g++
CXXFLAGS ?= -O3 -march=x86-64-v3
# the prediction must be reproducible: no FP contraction, no fast-math
override CXXFLAGS += -std=c++17 -fno-rtti -fno-exceptions -ffp-contract=off -fno-fast-math -fwrapv -pthread -Wall -Wextra -Wno-misleading-indentation
INCS = $(wildcard *.inc)

all: exjpeg
exjpeg: exjpeg.cpp $(INCS)
	$(CXX) $(CXXFLAGS) exjpeg.cpp -o $@ $(LDFLAGS)
test/modelcheck: test/modelcheck.cpp $(INCS)
	$(CXX) $(CXXFLAGS) test/modelcheck.cpp -o $@ $(LDFLAGS)
# tables.inc is part of the source: every build has to use the same numbers, so it's only made on request
tables: gen/tables.cpp
	$(CXX) -std=c++17 -O1 gen/tables.cpp -o gen/tables
	gen/tables > tables.inc
clean:
	rm -f exjpeg test/modelcheck gen/tables
.PHONY: all clean tables
