CXX := clang++
CXXFLAGS := -O3 -std=c++20 -Wall -Wextra
EXACT_CXXFLAGS := -O3 -flto -std=c++20 -Wall -Wextra -pthread

all: solver/solver solver/bellman_p4 solver/exact_minisum

solver/solver: solver/solver.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

solver/bellman_p4: solver/bellman_p4.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

solver/exact_minisum: solver/exact_minisum.cpp
	$(CXX) $(EXACT_CXXFLAGS) $< -o $@

trees: solver/solver solver/bellman_p4 solver/exact_minisum
	python3 solver/generate_all.py
	python3 solver/verify.py

verify:
	python3 solver/verify.py
	python3 -m unittest discover -s tests -v
	bun test

clean:
	rm -f solver/solver solver/bellman_p4 solver/exact_minisum

.PHONY: all trees verify clean
