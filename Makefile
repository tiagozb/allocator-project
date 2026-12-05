CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic

.PHONY: all test clean

all: liballocator.so testharness

liballocator.so: allocator.c allocator.h
	$(CC) $(CFLAGS) -shared -fPIC allocator.c -o liballocator.so

testharness: testharness.c allocator.h liballocator.so
	$(CC) $(CFLAGS) testharness.c -L. -lallocator -Wl,-rpath,'$$ORIGIN' -o testharness

benchmark: benchmark.c allocator.c allocator.h
	$(CC) $(CFLAGS) -O2 benchmark.c allocator.c -o benchmark

test: testharness benchmark
	for t in tests/*.test; do ./testharness $$t || exit 1; done
	./benchmark

clean:
	rm -f liballocator.so testharness benchmark results.txt