CXX ?= c++
CXXFLAGS ?= -O2 -Wall -Wextra -Wpedantic
PREFIX ?= /usr/local
PYTHON ?= python3
EXE =
ifeq ($(OS),Windows_NT)
EXE = .exe
endif

sources := $(wildcard src/*.cpp)
objects := $(patsubst src/%.cpp,build/%.o,$(sources))

ruin$(EXE): $(objects)
	$(CXX) $(LDFLAGS) $^ -o $@

build/%.o: src/%.cpp
	@mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 -MMD -MP -c $< -o $@

-include $(objects:.o=.d)

.PHONY: test install clean bench
test: ruin$(EXE)
	$(PYTHON) -m unittest discover -s tests -v
install: ruin$(EXE)
	install -d "$(DESTDIR)$(PREFIX)/bin"
	install -m 755 $< "$(DESTDIR)$(PREFIX)/bin/"
clean:
	rm -rf build ruin$(EXE)
bench: ruin$(EXE)
	$(PYTHON) bench/measure.py
