#define _POSIX_C_SOURCE 200809L
#include "allocator.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Benchmark-owned storage; allocator alignment and header reservation are 40 B. */
enum { ALIGN = 40, BLOCK = 400, SLOTS = 8,
       SMALL_HEAP = ALIGN + SLOTS * (ALIGN + BLOCK), HEAP_BYTES = 40000,
       REPS = 1000 };
static uint8_t heap[HEAP_BYTES], input[4000], output[4000];
static const uint8_t pattern[] = {0xa5, 0x5a, 0xc3, 0x3c, 0x96};

static void check(int ok, const char *message) {
    if (!ok) {
        fprintf(stderr, "Benchmark error: %s\n", message);
        exit(EXIT_FAILURE);
    }
}

static void reset(size_t bytes) {
    check(bytes <= sizeof heap, "heap size");
    for (size_t i = 0; i < bytes; ++i) heap[i] = pattern[i % sizeof pattern];
    check(mm_init(heap, bytes) == 0, "mm_init");
}

static uint8_t *allocate(size_t n) {
    uint8_t *p = mm_malloc(n);
    check(p != NULL, "setup allocation");
    return p;
}

static uint64_t now_ns(void) {
    struct timespec t;
    check(clock_gettime(CLOCK_MONOTONIC, &t) == 0, "clock_gettime");
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}

/* Metric 1: mean elapsed time per allocator call, in microseconds.
   Exact-fit heaps keep traversal and splitting out of the measurement. */
static void runtime(void) {
    const size_t sizes[] = {40, 400, 4000};
    puts("RUNTIME | mean microseconds per call; 1000 repetitions; exact-fit heaps");
    printf("%10s %12s %12s %12s %12s\n", "Payload B", "Malloc", "Read", "Write", "Free");
    memset(input, 0x37, sizeof input);
    for (size_t j = 0; j < sizeof sizes / sizeof *sizes; ++j) {
        size_t n = sizes[j];
        uint64_t m = 0, r = 0, w = 0, f = 0, t;
        reset(n + 2 * ALIGN);
        for (unsigned i = 0; i < REPS; ++i) {
            t = now_ns();
            uint8_t *p = mm_malloc(n);
            m += now_ns() - t;
            check(p != NULL, "timed malloc");
            t = now_ns();
            size_t written = mm_write(p, 0, input, n);
            w += now_ns() - t;
            check(written == n, "timed write");
            t = now_ns();
            size_t read = mm_read(p, 0, output, n);
            r += now_ns() - t;
            check(read == n && memcmp(input, output, n) == 0, "timed read");
            t = now_ns();
            mm_free(p);
            f += now_ns() - t;
        }
        printf("%10zu %12.3f %12.3f %12.3f %12.3f\n", n,
               (double)m / REPS / 1000, (double)r / REPS / 1000,
               (double)w / REPS / 1000, (double)f / REPS / 1000);
    }
}

/* Utilisation: requested bytes successfully allocated / supplied heap. */
static void utilisation(void) {
    const size_t sizes[] = {40, 41, 400};
    puts("\nUTILISATION | 40000-byte heap; fill until allocation fails");
    printf("%10s %10s %12s %12s\n", "Request B", "Blocks", "Useful B", "Useful %");
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
        size_t count = 0;
        reset(HEAP_BYTES);
        while (mm_malloc(sizes[i]) != NULL) {
            ++count;
            check(count <= HEAP_BYTES / sizes[i], "over-allocation");
        }
        size_t useful = count * sizes[i];
        printf("%10zu %10zu %12zu %11.2f%%\n", sizes[i], count, useful,
               100.0 * useful / HEAP_BYTES);
    }
}

/* Fragmentation: exhaust free space with the largest requests first.
   Each row begins with a fresh heap of eight 400-byte allocations.
   The first successful request measures the largest contiguous payload;
   the sum measures payload recoverable using these descending requests. */
static void fragmentation(void) {
    const char *names[] = {"Four alternating", "Four adjacent", "All eight"};
    puts("\nFRAGMENTATION | 3560-byte heap; eight 400-byte blocks initially");
    printf("%-20s %12s %12s %12s\n", "Blocks freed", "Reusable B", "Largest B", "Frag. %");
    for (unsigned mode = 0; mode < 3; ++mode) {
        uint8_t *p[SLOTS];
        reset(SMALL_HEAP);
        for (unsigned i = 0; i < SLOTS; ++i) p[i] = allocate(BLOCK);
        unsigned count = mode == 2 ? SLOTS : SLOTS / 2;
        for (unsigned i = 0; i < count; ++i)
            mm_free(p[mode == 0 ? 2*i+1 : i]);
        size_t total = 0, largest = 0;
        for (size_t n = SMALL_HEAP - 2*ALIGN; n > 0; n -= ALIGN) {
            while (mm_malloc(n) != NULL) {
                if (largest == 0) largest = n;
                total += n;
                check(total <= SMALL_HEAP, "over-allocation in fragmentation test");
            }
        }
        check(total > 0, "no reusable memory");
        printf("%-20s %12zu %12zu %11.2f%%\n", names[mode], total, largest,
               100.0 * (1.0 - (double)largest / total));
    }
    puts("Frag. % = 100 * (1 - largest / reusable payload).");
}

/* Resilience: controlled bit flips into free headers near the start of
   the heap, with an additional mixed-fault case. Measure first allocation
   latency (recovery scanning), safe reusable payload and correct reads
   of unaffected live blocks after new allocations have been written. */
enum { FAULT_SLOTS = 32, FREE_SLOTS = FAULT_SLOTS / 2,
       FAULT_HEAP = ALIGN + FAULT_SLOTS * (ALIGN + BLOCK), TRIALS = 50 };
static void resilience(void) {
    const unsigned damaged[] = {0, 4, 8, 4};
    const char *names[] = {"None", "4 free headers", "8 free headers", "4 headers + 2 live"};
    puts("\nRESILIENCE | 50 fresh heaps per case; 16 live and 16 free 400-byte slots");
    printf("%-20s %12s %12s %15s %13s\n", "Faults", "Reuse B/heap", "Retained %", "Healthy reads", "First us");
    for (unsigned mode = 0; mode < 4; ++mode) {
        unsigned reused = 0, reads = 0, expected_reads = 0;
        uint64_t elapsed = 0;
        for (unsigned trial = 0; trial < TRIALS; ++trial) {
            uint8_t *p[FAULT_SLOTS];
            unsigned used[FAULT_SLOTS] = {0};
            reset(FAULT_HEAP);
            for (unsigned i = 0; i < FAULT_SLOTS; ++i) {
                p[i] = allocate(BLOCK);
                memset(input, 0x30 + i, BLOCK);
                check(mm_write(p[i], 0, input, BLOCK) == BLOCK, "initial write");
            }
            for (unsigned i = 1; i < FAULT_SLOTS; i += 2) mm_free(p[i]);
            uint8_t bit = (uint8_t)(1u << (trial % 8));
            for (unsigned i = 0; i < damaged[mode]; ++i)
                p[2*i+1][-ALIGN] ^= bit;
            if (mode == 3) {
                p[0][trial % BLOCK] ^= bit;
                p[2][-ALIGN] ^= bit;
                check(mm_read(p[0], 0, output, BLOCK) == 0, "bad payload accepted");
                check(mm_read(p[2], 0, output, BLOCK) == 0, "bad metadata accepted");
                mm_free(p[0]);
                mm_free(p[2]);
            }
            for (unsigned i = 0; i < FREE_SLOTS + 1; ++i) {
                uint64_t start = i == 0 ? now_ns() : 0;
                uint8_t *q = mm_malloc(BLOCK);
                if (i == 0) elapsed += now_ns() - start;
                if (q == NULL) break;
                unsigned slot = FAULT_SLOTS;
                for (unsigned j = 1; j < FAULT_SLOTS; j += 2)
                    if (p[j] == q) slot = j;
                check(slot < FAULT_SLOTS && !used[slot], "unexpected or repeated allocation");
                check(slot / 2 >= damaged[mode], "corrupted header reused");
                used[slot] = 1;
                memset(input, 0x71, BLOCK);
                check(mm_write(q, 0, input, BLOCK) == BLOCK, "replacement write");
                check(mm_read(q, 0, output, BLOCK) == BLOCK &&
                      memcmp(input, output, BLOCK) == 0, "replacement read");
                ++reused;
            }
            for (unsigned i = 0; i < FAULT_SLOTS; i += 2) {
                size_t got = mm_read(p[i], 0, output, BLOCK);
                if (mode == 3 && (i == 0 || i == 2)) {
                    check(got == 0, "damaged live block accepted after reuse");
                    continue;
                }
                ++expected_reads;
                if (got != 0) {
                    memset(input, 0x30 + i, BLOCK);
                    check(got == BLOCK && memcmp(input, output, BLOCK) == 0, "live data changed");
                    ++reads;
                }
            }
        }
        if (mode == 0) check(reused == TRIALS * FREE_SLOTS && reads == expected_reads,
                             "healthy baseline incomplete");
        printf("%-20s %12.0f %11.2f%% %7u/%-7u %13.3f\n", names[mode],
               (double)reused * BLOCK / TRIALS,
               100.0 * reused / (TRIALS * FREE_SLOTS), reads, expected_reads,
               (double)elapsed / TRIALS / 1000.0);
    }
    puts("Retained %: reusable free payload relative to the healthy 6400 B baseline.");
    puts("First us: mean time of first malloc attempt, including recovery scanning.");
    puts("Corrupt the earliest free headers; mixed case also damages one live payload");
    puts("and one live header. Damaged live reads must fail; unsafe reuse aborts.");
}

int main(void) {
    runtime();
    utilisation();
    fragmentation();
    resilience();
    return EXIT_SUCCESS;
}
