The foundation for my memory allocator design was based on section 9.9 of Computer Systems, a Programmer's Perspective[^csapp], detailing the functionality of a dynamic memory allocator. I adapted the solution used in this book, removing footers and instead replacing with a doubly-linked implicit free list header structure.

To implement the checksums for fault detection, I used a 32-bit cyclic-redundancy-check (CRC32), and I used Mark Benly's Understanding the CRC32 Header: A Deep Dive into Cyclic Redundancy Check[^markb] as a reference for this.

AI tools were used only in writing the benchmark.c file used for the quantitative analysis in my report. They were also used for research during the design of the allocator.