CXX := clang++
CXXFLAGS := -O3 -std=c++20 -Wall -Wextra -pthread
EXACT_CXXFLAGS := -O3 -flto -std=c++20 -Wall -Wextra -pthread

all: solver/solver solver/bellman_p4 solver/exact_minisum solver/prove_hard_lb solver/prove_avg_lb solver/scan_all_14855

solver/solver: solver/solver.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

solver/bellman_p4: solver/bellman_p4.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

solver/exact_minisum: solver/exact_minisum.cpp
	$(CXX) $(EXACT_CXXFLAGS) $< -o $@

solver/prove_hard_lb: solver/prove_hard_lb.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

solver/prove_avg_lb: solver/prove_avg_lb.cpp
	$(CXX) $(EXACT_CXXFLAGS) $< -o $@

solver/scan_all_14855: solver/scan_all_14855.cpp
	$(CXX) $(EXACT_CXXFLAGS) $< -o $@

trees: solver/solver solver/bellman_p4 solver/exact_minisum
	python3 solver/generate_all.py
	python3 solver/verify.py

verify:
	python3 solver/verify.py
	python3 -m unittest discover -s tests -v
	bun test

clean:
	rm -f solver/solver solver/bellman_p4 solver/exact_minisum solver/prove_hard_lb solver/prove_avg_lb solver/scan_all_14855

.PHONY: all trees verify clean
