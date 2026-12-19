CXX ?= c++
FLAGS = -std=c++17 -O2 -Wall -Wextra -Wpedantic -pthread -Isrc
.PHONY: all test bench clean
all: pocketkv
pocketkv: src/server.cpp src/store.hpp
	$(CXX) $(FLAGS) $(CXXFLAGS) $< -o $@
unit: tests/unit.cpp src/store.hpp
	$(CXX) $(FLAGS) $(CXXFLAGS) $< -o $@
test: pocketkv unit
	./unit
	python3 tests/network.py
bench: src/bench.cpp src/store.hpp
	$(CXX) $(FLAGS) $(CXXFLAGS) $< -o benchmark
	./benchmark
clean:
	rm -f pocketkv unit benchmark
