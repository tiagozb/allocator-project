To analyse the performance of my allocator, I ran 4 benchmark tests.

| Payload (B) | Malloc (µs) | Read (µs) | Write (µs) | Free (µs) |
| ---: | ---: | ---: | ---: | ---: |
| 40 | 0.700 | 0.437 | 0.703 | 0.703 |
| 400 | 3.669 | 3.193 | 6.213 | 3.591 |
| 4000 | 31.790 | 29.285 | 58.306 | 30.986 |
{@tbl:runtime|Mean operation latency over 1000 repetitions}

Test 1 initialises a heap of space for exactly one allocation, and calls malloc, read, write and free, then repeats to get the mean time taken. Here we see that the function runtimes scale approximately linearly with payload size, as block validation takes up the main computation time, which is O(n) with respect to block size. We also see write taking roughly twice as long as read, this is due to the cost of recomputing the payload checksum for each call.

| Request (B) | Blocks | Useful payload (B) | Utilisation (%) |
| ---: | ---: | ---: | ---: |
| 40 | 499 | 19960 | 49.90 |
| 41 | 333 | 13653 | 34.13 |
| 400 | 90 | 36000 | 90.00 |
{@tbl:utilisation|Memory utilisation of a 40000-byte heap filled until allocation failure}

Test 2 repeatedly allocates fixed-size payloads of 40, 41 and 400 bytes within a 40,000-byte heap until allocation fails. Here, we see that smaller allocations lead to much lower utilisation of the heap due to the overhead required for each block. We also see internal fragmentation when allocations that aren't multiples of 40 are made, reducing utilisation, due to the padding required to maintain alignment throughout the heap.

| Blocks freed | Reusable (B) | Largest allocation (B) | Fragmentation (%) |
| --- | ---: | ---: | ---: |
| Four alternating | 1600 | 400 | 75.00 |
| Four adjacent | 1720 | 1720 | 0.00 |
| All eight | 3480 | 3480 | 0.00 |
{@tbl:fragmentation|External fragmentation following selective deallocation in a 3560-byte heap}

Test 3 quantifies external fragmentation using patterns of alternating free blocks, and adjacent free blocks. We see that with 4 alternating free blocks, even with 1600B of usable space we are only able to make an allocation of 400B.

| Injected faults | Reusable (B) | Retained (%) | Healthy reads | First malloc (µs) |
| --- | ---: | ---: | ---: | ---: |
| None | 6400 | 100.00 | 800/800 | 3.580 |
| 4 free headers | 4800 | 75.00 | 800/800 | 11.700 |
| 8 free headers | 3200 | 50.00 | 800/800 | 19.100 |
| 4 headers + 2 live | 4800 | 75.00 | 700/700 | 12.960 |
{@tbl:resilience|Retained capacity, data availability and allocation latency across 50 trials per fault condition}

Test 4 injects corruption into headers and payloads of a heap with 32 alternating free and allocated blocks. We can see that the allocator is able to maintain access to all other blocks with no metadata corruption, but this incurs a time penalty as the allocator has to search in 40 byte increments to find the next header.