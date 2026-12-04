CXX := clang++
CXXFLAGS := -O3 -std=c++20 -Wall -Wextra

all: solver/solver

solver/solver: solver/solver.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

trees: solver/solver
	python3 solver/generate_all.py
	python3 solver/verify.py

verify:
	python3 solver/verify.py
	bun test

clean:
	rm -f solver/solver

.PHONY: all trees verify clean
