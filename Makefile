CXX ?= c++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter

.PHONY: all build tool helper check selfcheck analyze bench clean

all: build/meal-forensics build/receipt_fields

build/meal-forensics: src/meal_forensics.cpp | build
	$(CXX) $(CXXFLAGS) $< -o $@

build/receipt_fields: fixture/receipt_fields.cpp | build
	$(CXX) -std=c++17 -O2 -Wall -Wextra $< -o $@

build:
	mkdir -p build

# Stage + checksum the bench ELFs exactly like run.sh build
bench-stage:
	sh run.sh build

check: all
	./build/meal-forensics selfcheck --root samples

analyze: all
	./build/meal-forensics analyze --root samples --out out

bench: all
	./build/meal-forensics bench-check --root samples --out out

clean:
	rm -f build/meal-forensics build/receipt_fields
