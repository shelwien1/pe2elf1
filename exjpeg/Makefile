# The C++ library isn't used at all, so the C driver is enough for linking, and -nostdinc++ keeps it that way
ifeq ($(origin CXX),default)
CXX       = gcc
endif
CXXFLAGS ?= -O3 -march=x86-64-v3
# the prediction must be reproducible: no FP contraction, no fast-math
override CXXFLAGS += -std=c++17 -nostdinc++ -fno-rtti -fno-exceptions -ffp-contract=off -fno-fast-math -fwrapv -Wall -Wextra -Wno-misleading-indentation
# Windows has its own threads
ifeq ($(findstring mingw,$(shell $(CXX) -dumpmachine))$(findstring windows,$(shell $(CXX) -dumpmachine)),)
override CXXFLAGS += -pthread
endif
INCS = $(wildcard *.inc)

all: exjpeg
exjpeg: exjpeg.cpp $(INCS)
	$(CXX) $(CXXFLAGS) exjpeg.cpp -o $@ $(LDFLAGS) -lm
test/modelcheck: test/modelcheck.cpp $(INCS)
	$(CXX) $(CXXFLAGS) test/modelcheck.cpp -o $@ $(LDFLAGS) -lm
# tables.inc is part of the source: every build has to use the same numbers, so it's only made on request
tables: gen/tables.cpp
	$(CXX) -O1 gen/tables.cpp -o gen/tables -lm
	gen/tables > tables.inc
clean:
	rm -f exjpeg test/modelcheck gen/tables
.PHONY: all clean tables
