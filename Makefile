# Project automation for Gale (host tests, training, benchmarks, and chart generation).
# Works on macOS/Linux (make) and Windows MSYS2 (mingw32-make).

PIO ?= pio
PYTHON ?= python
CXX ?= g++
CXXFLAGS := -std=c++23 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wdouble-promotion -Werror -Ilib/core/src

.PHONY: help test test-san golden train export bench results format clean

help:
	@echo "Targets:"
	@echo "  make test       Run host unit & golden tests via PlatformIO (lib/core)"
	@echo "  make test-san   Run host tests with AddressSanitizer + UBSan"
	@echo "  make golden     Compile and run standalone C++23 golden test (no PIO needed)"
	@echo "  make train      Download KNYC data (if missing) and train MLP models"
	@echo "  make export     Export weights.hpp and data/golden.csv from trained checkpoints"
	@echo "  make bench      Run host benchmarks (Chart D) and record to results/results.csv"
	@echo "  make results    Regenerate Charts A-D from results/results.csv and 2025 backtest"
	@echo "  make format     Format C++ sources with clang-format"

test:
	$(PIO) test -e native

test-san:
	$(PIO) test -e native-san

golden:
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -O2 host/golden_test.cpp -o build/golden_test
	./build/golden_test data/golden.csv

train:
	$(PYTHON) train/fetch_data.py
	$(PYTHON) train/train.py

export:
	$(PYTHON) train/export.py

bench:
	@mkdir -p build results
	$(CXX) $(CXXFLAGS) -O2 -Ibench bench/host_bench.cpp -o build/host_bench
	./build/host_bench data/golden.csv results/results.csv $$(git rev-parse --short HEAD)
	$(PYTHON) bench/python_bench.py $$(git rev-parse --short HEAD)

results:
	@mkdir -p build results
	$(CXX) $(CXXFLAGS) -O2 host/backtest.cpp -o build/backtest
	./build/backtest data/knyc_2025.csv results/backtest_2025.csv $$(git rev-parse --short HEAD)
	$(PYTHON) results/plot_charts.py

format:
	clang-format -i include/*.hpp src/*.cpp lib/core/src/wx/*.hpp test/test_core/*.cpp

clean:
	rm -rf build
