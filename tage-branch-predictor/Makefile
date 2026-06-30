CXX      ?= g++
CXXFLAGS ?= -O2 -std=c++17 -Wall -Wextra

tage: main.cpp tage.hpp predictors.hpp generators.hpp
	$(CXX) $(CXXFLAGS) main.cpp -o tage

.PHONY: run suite clean
run: tage
	./tage

suite: tage
	./tage --suite

clean:
	rm -f tage
