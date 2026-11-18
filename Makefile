CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic

all: liballocator.so testharness

liballocator.so: allocator.c allocator.h
	$(CC) $(CFLAGS) -shared -fPIC allocator.c -o liballocator.so

testharness: testharness.c allocator.h liballocator.so
	$(CC) $(CFLAGS) testharness.c -L. -lallocator -Wl,-rpath,'$$ORIGIN' -o testharness

clean:
	rm -f liballocator.so testharness